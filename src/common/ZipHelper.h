#pragma once

#include "StringUtil.h"
#include "miniz.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace pbox {

/**
 * 基于 MIT 开源库 miniz 的轻量级 ZIP64 压缩与解压封装。
 *
 * 特性：
 * - 支持 Unicode（UTF-8）文件名与 ZIP64 大文件（单包可达 4GB）；
 * - 写入时采用自定义流回调，支持实时追踪当前压缩体积并在超过上限（如 4 GB）时立即中止；
 * - 解压时严格校验目标路径前缀，彻底防止 Zip-Slip 路径穿越漏洞。
 */
namespace zip {

struct ZipProgress {
    int processedFiles = 0;
    int totalFiles = 0;
    std::wstring currentFile;
    uint64_t currentBytes = 0;
};

struct ZipCreateResult {
    bool success = false;
    bool exceededLimit = false;
    bool cancelled = false;
    uint64_t finalBytes = 0;
    std::wstring errorMessage;
};

struct ZipExtractResult {
    bool success = false;
    bool sharingViolation = false;
    int extractedFiles = 0;
    std::wstring errorMessage;
};

namespace detail {
struct BoundedWriteContext {
    FILE* fp = nullptr;
    uint64_t maxBytes = 0;
    uint64_t currentPos = 0;
    uint64_t totalSize = 0;
    bool limitExceeded = false;
};

inline size_t BoundedWriteFunc(void* opaque, mz_uint64 fileOfs, const void* buf, size_t n) {
    auto* ctx = static_cast<BoundedWriteContext*>(opaque);
    if (!ctx || !ctx->fp || ctx->limitExceeded) return 0;

    if (fileOfs + n >= ctx->maxBytes) {
        ctx->limitExceeded = true;
        return 0;
    }

    if (fileOfs != ctx->currentPos) {
        if (_fseeki64(ctx->fp, static_cast<__int64>(fileOfs), SEEK_SET) != 0) {
            return 0;
        }
        ctx->currentPos = fileOfs;
    }

    size_t written = std::fwrite(buf, 1, n, ctx->fp);
    ctx->currentPos += written;
    if (ctx->currentPos > ctx->totalSize) {
        ctx->totalSize = ctx->currentPos;
    }
    return written;
}

inline size_t FileReadFunc(void* opaque, mz_uint64 fileOfs, void* buf, size_t n) {
    auto* fp = static_cast<FILE*>(opaque);
    if (!fp) return 0;
    if (_fseeki64(fp, static_cast<__int64>(fileOfs), SEEK_SET) != 0) return 0;
    return std::fread(buf, 1, n, fp);
}
} // namespace detail

/// 将指定目录下所有文件压缩为标准 ZIP 文件（支持排除回调、进度回调、取消令牌与硬体积上限拦截）。
inline ZipCreateResult CreateZipFromDirectory(
    const std::filesystem::path& sourceDir,
    const std::filesystem::path& outputZipPath,
    uint64_t maxOutputBytes,
    const std::function<bool(const std::filesystem::path&)>& shouldExclude,
    const std::function<void(const ZipProgress&)>& onProgress,
    const std::atomic<bool>* cancelFlag) {

    ZipCreateResult res{};
    namespace fs = std::filesystem;

    std::error_code ec;
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(sourceDir, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) { ec.clear(); continue; }
        if (!entry.is_regular_file(ec)) continue;
        fs::path full = fs::weakly_canonical(entry.path(), ec);
        if (ec) { full = entry.path(); ec.clear(); }
        if (shouldExclude && shouldExclude(full)) continue;
        files.push_back(full);
    }

    FILE* outFp = nullptr;
    if (_wfopen_s(&outFp, outputZipPath.c_str(), L"wb") != 0 || !outFp) {
        res.errorMessage = L"Cannot create temporary zip archive.";
        return res;
    }

    detail::BoundedWriteContext wctx{};
    wctx.fp = outFp;
    wctx.maxBytes = maxOutputBytes;

    mz_zip_archive archive{};
    archive.m_pWrite = detail::BoundedWriteFunc;
    archive.m_pIO_opaque = &wctx;

    if (!mz_zip_writer_init(&archive, 0)) {
        std::fclose(outFp);
        res.errorMessage = L"Failed to initialize miniz ZIP writer.";
        return res;
    }

    int total = static_cast<int>(files.size());
    int done = 0;

    for (const auto& filePath : files) {
        if (cancelFlag && cancelFlag->load()) {
            mz_zip_writer_end(&archive);
            std::fclose(outFp);
            fs::remove(outputZipPath, ec);
            res.cancelled = true;
            return res;
        }

        fs::path rel = fs::relative(filePath, sourceDir, ec);
        std::wstring relW = rel.wstring();
        std::wstring zipNameW = str::ReplaceAll(relW, L"\\", L"/");
        std::string zipNameUtf8 = str::WideToUtf8(zipNameW);

        if (onProgress) {
            onProgress(ZipProgress{ done, total, relW, wctx.totalSize });
        }

        // 流式读取源文件写入 ZIP（支持任意大小文件，不一次性加载大文件进内存）
        FILE* srcFp = nullptr;
        if (_wfopen_s(&srcFp, filePath.c_str(), L"rb") != 0 || !srcFp) {
            ++done;
            continue;
        }

        _fseeki64(srcFp, 0, SEEK_END);
        __int64 fileSize = _ftelli64(srcFp);
        _fseeki64(srcFp, 0, SEEK_SET);
        if (fileSize < 0) fileSize = 0;

        mz_bool ok = mz_zip_writer_add_read_buf_callback(
            &archive,
            zipNameUtf8.c_str(),
            detail::FileReadFunc,
            srcFp,
            static_cast<mz_uint64>(fileSize),
            nullptr,
            nullptr,
            0,
            static_cast<mz_uint>(MZ_DEFAULT_COMPRESSION),
            nullptr,
            0,
            nullptr,
            0);

        std::fclose(srcFp);

        if (!ok) {
            mz_zip_writer_end(&archive);
            std::fclose(outFp);
            fs::remove(outputZipPath, ec);
            if (wctx.limitExceeded) {
                res.exceededLimit = true;
            } else {
                res.errorMessage = L"Failed while compressing file: " + relW;
            }
            return res;
        }

        ++done;
        if (onProgress) {
            onProgress(ZipProgress{ done, total, relW, wctx.totalSize });
        }
    }

    mz_bool finalized = mz_zip_writer_finalize_archive(&archive);
    mz_zip_writer_end(&archive);
    std::fclose(outFp);

    if (!finalized || wctx.limitExceeded || wctx.totalSize >= maxOutputBytes) {
        fs::remove(outputZipPath, ec);
        if (wctx.limitExceeded || wctx.totalSize >= maxOutputBytes) {
            res.exceededLimit = true;
        } else {
            res.errorMessage = L"Failed to finalize ZIP central directory.";
        }
        return res;
    }

    res.success = true;
    res.finalBytes = wctx.totalSize;
    return res;
}

/// 将标准 ZIP 压缩包安全解压至 targetDir（自动创建多级缺失目录并严防 Zip-Slip 路径穿越）。
inline ZipExtractResult ExtractZipToDirectory(
    const std::filesystem::path& zipPath,
    const std::filesystem::path& targetDir,
    const std::function<void(const ZipProgress&)>& onProgress) {

    ZipExtractResult res{};
    namespace fs = std::filesystem;

    std::error_code ec;
    fs::create_directories(targetDir, ec);
    if (ec) {
        res.errorMessage = L"Failed to create target directory.";
        return res;
    }

    std::wstring rootNorm = fs::weakly_canonical(targetDir, ec).wstring();
    if (ec) { rootNorm = targetDir.wstring(); ec.clear(); }
    while (!rootNorm.empty() && (rootNorm.back() == L'\\' || rootNorm.back() == L'/')) {
        rootNorm.pop_back();
    }
    std::wstring rootPrefix = rootNorm + L"\\";

    FILE* inFp = nullptr;
    if (_wfopen_s(&inFp, zipPath.c_str(), L"rb") != 0 || !inFp) {
        res.errorMessage = L"Cannot open package.zip for reading.";
        return res;
    }

    _fseeki64(inFp, 0, SEEK_END);
    __int64 zipSize = _ftelli64(inFp);
    _fseeki64(inFp, 0, SEEK_SET);

    mz_zip_archive archive{};
    archive.m_pRead = detail::FileReadFunc;
    archive.m_pIO_opaque = inFp;

    if (!mz_zip_reader_init(&archive, static_cast<mz_uint64>(zipSize), 0)) {
        std::fclose(inFp);
        res.errorMessage = L"Invalid or corrupted ZIP archive.";
        return res;
    }

    mz_uint numEntries = mz_zip_reader_get_num_files(&archive);
    int total = static_cast<int>(numEntries);

    for (mz_uint i = 0; i < numEntries; ++i) {
        mz_zip_archive_file_stat st{};
        if (!mz_zip_reader_file_stat(&archive, i, &st)) continue;

        std::wstring entryW = str::Utf8ToWide(st.m_filename);
        std::wstring relWin = str::ReplaceAll(entryW, L"/", L"\\");

        // 统一基于规范化后的 rootNorm 拼接目标路径，彻底修复相对路径或符号链接/斜杠差异导致的误判漏解
        fs::path destPath = (fs::path(rootNorm) / relWin).lexically_normal();
        std::wstring destStr = destPath.wstring();
        if (!str::StartsWithIgnoreCase(destStr, rootPrefix) && !str::EqualsIgnoreCase(destStr, rootNorm)) {
            continue;
        }

        if (mz_zip_reader_is_file_a_directory(&archive, i)) {
            fs::create_directories(destPath, ec);
            continue;
        }

        fs::create_directories(destPath.parent_path(), ec);

        // 流式解压到目标文件，使用原生 CreateFileW 精准区分文件占用（ERROR_SHARING_VIOLATION）与其他错误
        HANDLE hOut = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hOut == INVALID_HANDLE_VALUE) {
            DWORD winErr = GetLastError();
            mz_zip_reader_end(&archive);
            std::fclose(inFp);
            res.sharingViolation = (winErr == ERROR_SHARING_VIOLATION || winErr == ERROR_LOCK_VIOLATION);
            res.errorMessage = destPath.wstring() + L" (Win32 error " + std::to_wstring(winErr) + L")";
            return res;
        }

        auto writeCb = [](void* opaque, mz_uint64 /*ofs*/, const void* buf, size_t n) -> size_t {
            DWORD written = 0;
            if (!WriteFile(static_cast<HANDLE>(opaque), buf, static_cast<DWORD>(n), &written, nullptr)) {
                return 0;
            }
            return static_cast<size_t>(written);
        };

        mz_bool ok = mz_zip_reader_extract_to_callback(&archive, i, writeCb, hOut, 0);
        CloseHandle(hOut);

        if (!ok) {
            mz_zip_reader_end(&archive);
            std::fclose(inFp);
            res.errorMessage = L"Failed to extract entry: " + entryW;
            return res;
        }

        res.extractedFiles++;
        if (onProgress) {
            onProgress(ZipProgress{ static_cast<int>(i + 1), total, entryW, st.m_uncomp_size });
        }
    }

    mz_zip_reader_end(&archive);
    std::fclose(inFp);
    res.success = true;
    return res;
}

} // namespace zip
} // namespace pbox
