#include "IconService.h"
#include "AppPaths.h"
#include "PathGuard.h"
#include "common/StringUtil.h"

#include <bcrypt.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <webp/decode.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace pbox {

namespace {

/// 使用 Windows 原生 CNG (bcrypt.dll) 计算字节数组的 SHA-256 小写十六进制摘要。
std::wstring ComputeSha256HexLower(const uint8_t* data, size_t len) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    std::wstring result;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        DWORD hashObjLen = 0, cbData = 0;
        BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&hashObjLen), sizeof(hashObjLen), &cbData, 0);
        std::vector<UCHAR> hashObj(hashObjLen);
        UCHAR digest[32]{};

        if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), hashObjLen, nullptr, 0, 0) == 0) {
            BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0);
            if (BCryptFinishHash(hHash, digest, sizeof(digest), 0) == 0) {
                wchar_t hex[65]{};
                for (int i = 0; i < 32; ++i) {
                    swprintf_s(hex + i * 2, 3, L"%02x", digest[i]);
                }
                result = hex;
            }
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return result;
}

std::wstring SanitizeFileName(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
            (c >= L'0' && c <= L'9') || c == L'-' || c == L'_') {
            out.push_back(c);
        }
    }
    if (out.size() > 24) out.resize(24);
    if (out.empty()) out = L"icon";
    return out;
}

bool ReadWholeFile(const fs::path& p, std::vector<uint8_t>& out) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    auto sz = ifs.tellg();
    if (sz <= 0 || sz > 32 * 1024 * 1024) return false; // 限制单张图标不超过 32 MB
    out.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), sz));
}

} // namespace

IconService::IconService() {
    EnsureWic();
}

bool IconService::IsSupportedExtension(const std::wstring& ext) {
    return str::EqualsIgnoreCase(ext, L".png") ||
           str::EqualsIgnoreCase(ext, L".jpg") ||
           str::EqualsIgnoreCase(ext, L".jpeg") ||
           str::EqualsIgnoreCase(ext, L".webp") ||
           str::EqualsIgnoreCase(ext, L".ico");
}

bool IconService::EnsureWic() {
    if (wic_) return true;
    return SUCCEEDED(CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_)));
}

void IconService::ClearD2DCache() {
    appLogoBitmap_.Reset();
    bitmapCache_.clear();
}

DecodedBitmap IconService::DecodeWebP(const uint8_t* data, size_t size) {
    DecodedBitmap out{};
    if (!data || size == 0) return out;

    int w = 0, h = 0;
    uint8_t* bgra = WebPDecodeBGRA(data, size, &w, &h);
    if (!bgra || w <= 0 || h <= 0) {
        if (bgra) WebPFree(bgra);
        return out;
    }

    out.width = static_cast<uint32_t>(w);
    out.height = static_cast<uint32_t>(h);
    size_t count = static_cast<size_t>(w) * h;
    out.premulBgra.resize(count * 4);

    // Direct2D 要求预乘 Alpha（Premultiplied BGRA32）
    for (size_t i = 0; i < count; ++i) {
        uint8_t b = bgra[i * 4 + 0];
        uint8_t g = bgra[i * 4 + 1];
        uint8_t r = bgra[i * 4 + 2];
        uint8_t a = bgra[i * 4 + 3];
        out.premulBgra[i * 4 + 0] = static_cast<uint8_t>((b * a + 127) / 255);
        out.premulBgra[i * 4 + 1] = static_cast<uint8_t>((g * a + 127) / 255);
        out.premulBgra[i * 4 + 2] = static_cast<uint8_t>((r * a + 127) / 255);
        out.premulBgra[i * 4 + 3] = a;
    }

    // 高分辨率自定义 WebP 图标通过 WIC Fant 区域平均滤波器预缩放到 128px 以内，彻底杜绝缩小渲染锯齿
    constexpr uint32_t kMaxIconSide = 128;
    if ((out.width > kMaxIconSide || out.height > kMaxIconSide) && EnsureWic()) {
        ComPtr<IWICBitmap> srcBmp;
        if (SUCCEEDED(wic_->CreateBitmapFromMemory(
                out.width, out.height, GUID_WICPixelFormat32bppPBGRA,
                out.width * 4, static_cast<UINT>(out.premulBgra.size()), out.premulBgra.data(), &srcBmp))) {
            double scale = static_cast<double>(kMaxIconSide) / static_cast<double>(std::max(out.width, out.height));
            UINT dstW = std::max(1U, static_cast<UINT>(std::lround(out.width * scale)));
            UINT dstH = std::max(1U, static_cast<UINT>(std::lround(out.height * scale)));
            ComPtr<IWICBitmapScaler> scaler;
            if (SUCCEEDED(wic_->CreateBitmapScaler(&scaler)) &&
                SUCCEEDED(scaler->Initialize(srcBmp.Get(), dstW, dstH, WICBitmapInterpolationModeFant))) {
                std::vector<uint8_t> scaled(static_cast<size_t>(dstW) * dstH * 4);
                if (SUCCEEDED(scaler->CopyPixels(nullptr, dstW * 4, static_cast<UINT>(scaled.size()), scaled.data()))) {
                    out.width = dstW;
                    out.height = dstH;
                    out.premulBgra = std::move(scaled);
                }
            }
        }
    }

    WebPFree(bgra);
    return out;
}

DecodedBitmap IconService::DecodeWithWic(const uint8_t* data, size_t size, bool pickLargestIcoFrame) {
    DecodedBitmap out{};
    if (!EnsureWic() || !data || size == 0) return out;

    ComPtr<IStream> memStream;
    memStream.Attach(SHCreateMemStream(data, static_cast<UINT>(size)));
    if (!memStream) return out;

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic_->CreateDecoderFromStream(memStream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder))) {
        return out;
    }

    UINT frameCount = 0;
    if (FAILED(decoder->GetFrameCount(&frameCount)) || frameCount == 0) return out;

    UINT bestIndex = 0;
    if (pickLargestIcoFrame && frameCount > 1) {
        uint64_t bestArea = 0;
        for (UINT i = 0; i < frameCount; ++i) {
            ComPtr<IWICBitmapFrameDecode> fr;
            if (SUCCEEDED(decoder->GetFrame(i, &fr))) {
                UINT fw = 0, fh = 0;
                if (SUCCEEDED(fr->GetSize(&fw, &fh))) {
                    uint64_t area = static_cast<uint64_t>(fw) * fh;
                    if (area >= bestArea) {
                        bestArea = area;
                        bestIndex = i;
                    }
                }
            }
        }
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(bestIndex, &frame))) return out;

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic_->CreateFormatConverter(&converter))) return out;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return out;
    }

    UINT w = 0, h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0) return out;

    // 对超大位图（>128px）使用 WIC Fant 区域加权滤波预抗锯齿下采样，配合 D2D 高质量三次插值彻底消除锯齿
    constexpr UINT kMaxIconSide = 128;
    ComPtr<IWICBitmapSource> finalSource = converter;
    if (w > kMaxIconSide || h > kMaxIconSide) {
        double scale = static_cast<double>(kMaxIconSide) / static_cast<double>(std::max(w, h));
        UINT dstW = std::max(1U, static_cast<UINT>(std::lround(w * scale)));
        UINT dstH = std::max(1U, static_cast<UINT>(std::lround(h * scale)));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic_->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(converter.Get(), dstW, dstH, WICBitmapInterpolationModeFant))) {
            finalSource = scaler;
            w = dstW;
            h = dstH;
        }
    }

    out.width = w;
    out.height = h;
    out.premulBgra.resize(static_cast<size_t>(w) * h * 4);
    if (FAILED(finalSource->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.premulBgra.size()), out.premulBgra.data()))) {
        out = {};
    }
    return out;
}

DecodedBitmap IconService::DecodeImageBytes(const uint8_t* data, size_t size, const std::wstring& extLower) {
    if (extLower == L".webp") {
        return DecodeWebP(data, size);
    }
    return DecodeWithWic(data, size, extLower == L".ico");
}

DecodedBitmap IconService::ExtractShellIcon(const std::wstring& fullPath, bool isDirectory) {
    DecodedBitmap out{};
    if (!EnsureWic()) return out;

    HICON hIcon = nullptr;
    DWORD attrs = isDirectory ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;

    // 优先通过 SHGetImageList(SHIL_EXTRALARGE) 提取清晰 48×48 系统图标
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(fullPath.c_str(), attrs, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX)) {
        ComPtr<IImageList> imgList;
        if (SUCCEEDED(SHGetImageList(SHIL_EXTRALARGE, IID_PPV_ARGS(&imgList))) && imgList) {
            imgList->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &hIcon);
        }
    }

    // 兜底：使用传统大图标提取
    if (!hIcon) {
        SHFILEINFOW sfi2{};
        if (SHGetFileInfoW(fullPath.c_str(), attrs, &sfi2, sizeof(sfi2), SHGFI_ICON | SHGFI_LARGEICON)) {
            hIcon = sfi2.hIcon;
        }
    }

    if (!hIcon) return out;

    ComPtr<IWICBitmap> wicBmp;
    HRESULT hr = wic_->CreateBitmapFromHICON(hIcon, &wicBmp);
    DestroyIcon(hIcon);
    if (FAILED(hr) || !wicBmp) return out;

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic_->CreateFormatConverter(&conv))) return out;
    if (FAILED(conv->Initialize(wicBmp.Get(), GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return out;
    }

    UINT w = 0, h = 0;
    if (FAILED(conv->GetSize(&w, &h)) || w == 0 || h == 0) return out;

    out.width = w;
    out.height = h;
    out.premulBgra.resize(static_cast<size_t>(w) * h * 4);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.premulBgra.size()), out.premulBgra.data()))) {
        out = {};
    }
    return out;
}

ID2D1Bitmap* IconService::UploadToD2D(ID2D1RenderTarget* rt, const DecodedBitmap& bmp) {
    if (!rt || !bmp.IsValid()) return nullptr;
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    ID2D1Bitmap* raw = nullptr;
    if (FAILED(rt->CreateBitmap(D2D1::SizeU(bmp.width, bmp.height), bmp.premulBgra.data(), bmp.width * 4, &props, &raw))) {
        return nullptr;
    }
    return raw;
}

ID2D1Bitmap* IconService::GetAppLogoBitmap(ID2D1RenderTarget* rt, HINSTANCE hInst, int resourceId) {
    if (!rt) return nullptr;
    std::wstring cacheKey = L"RES:" + std::to_wstring(resourceId);
    auto it = bitmapCache_.find(cacheKey);
    if (it != bitmapCache_.end()) {
        return it->second.Get();
    }

    HRSRC hRes = FindResourceW(hInst, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (!hRes) return nullptr;
    HGLOBAL hMem = LoadResource(hInst, hRes);
    if (!hMem) return nullptr;
    const auto* ptr = static_cast<const uint8_t*>(LockResource(hMem));
    DWORD sz = SizeofResource(hInst, hRes);
    if (!ptr || sz == 0) return nullptr;

    DecodedBitmap bmp = DecodeWithWic(ptr, sz, false);
    ComPtr<ID2D1Bitmap> d2d;
    d2d.Attach(UploadToD2D(rt, bmp));
    if (!d2d) return nullptr;

    bitmapCache_[cacheKey] = d2d;
    return d2d.Get();
}

ID2D1Bitmap* IconService::LoadCustomIconCached(ID2D1RenderTarget* rt, const std::wstring& path) {
    if (path.empty()) return nullptr;

    fs::path p(path);
    fs::path full = p.is_absolute() ? p.lexically_normal() : (AppPaths::Instance().BaseDirectory() / p).lexically_normal();
    std::wstring cacheKey = L"CUSTOM:" + str::ToLower(full.wstring());

    auto it = bitmapCache_.find(cacheKey);
    if (it != bitmapCache_.end()) {
        return it->second.Get();
    }

    std::error_code ec;
    if (!fs::is_regular_file(full, ec)) return nullptr;

    std::wstring ext = str::ToLower(full.extension().wstring());
    if (!IsSupportedExtension(ext)) return nullptr;

    std::vector<uint8_t> bytes;
    if (!ReadWholeFile(full, bytes)) return nullptr;

    DecodedBitmap bmp = DecodeImageBytes(bytes.data(), bytes.size(), ext);
    if (!bmp.IsValid()) return nullptr;

    ComPtr<ID2D1Bitmap> d2d;
    d2d.Attach(UploadToD2D(rt, bmp));
    if (!d2d) return nullptr;

    bitmapCache_[cacheKey] = d2d;
    return d2d.Get();
}

ID2D1Bitmap* IconService::LoadShellIconCached(ID2D1RenderTarget* rt, const std::wstring& fullPath, bool isDirectory) {
    std::wstring cacheKey = std::wstring(isDirectory ? L"DIR:" : L"FILE:") + str::ToLower(fullPath);
    auto it = bitmapCache_.find(cacheKey);
    if (it != bitmapCache_.end()) {
        return it->second.Get();
    }

    DecodedBitmap bmp = ExtractShellIcon(fullPath, isDirectory);
    if (!bmp.IsValid()) return nullptr;

    ComPtr<ID2D1Bitmap> d2d;
    d2d.Attach(UploadToD2D(rt, bmp));
    if (!d2d) return nullptr;

    bitmapCache_[cacheKey] = d2d;
    return d2d.Get();
}

ResolvedIcon IconService::ResolveToolIcon(ID2D1RenderTarget* rt, const ToolShortcut& tool) {
    return ResolvePreviewIcon(rt, tool.useCustomIcon, tool.customIconPath, tool.target);
}

ResolvedIcon IconService::ResolvePreviewIcon(
    ID2D1RenderTarget* rt,
    bool useCustomIcon,
    const std::wstring& customPath,
    const std::wstring& target) {

    if (useCustomIcon) {
        // 规则：启用了自定义图标，若按路径找不到或已损坏则显示“损坏的图标”
        ID2D1Bitmap* customBmp = LoadCustomIconCached(rt, customPath);
        if (customBmp) {
            return ResolvedIcon{ ResolvedIconKind::Bitmap, customBmp };
        }
        return ResolvedIcon{ ResolvedIconKind::BrokenCustom, nullptr };
    }

    auto resolved = PathGuard::ResolveStoredTarget(target);
    if (resolved.type == ToolTargetType::Url) {
        return ResolvedIcon{ ResolvedIconKind::UrlGlobe, nullptr };
    }
    if (!resolved.isWithinBoundary || resolved.type == ToolTargetType::Unknown) {
        return ResolvedIcon{ ResolvedIconKind::MissingTarget, nullptr };
    }

    ID2D1Bitmap* shellBmp = LoadShellIconCached(rt, resolved.fullPathOrUrl, resolved.type == ToolTargetType::Folder);
    if (shellBmp) {
        return ResolvedIcon{ ResolvedIconKind::Bitmap, shellBmp };
    }
    return ResolvedIcon{ ResolvedIconKind::MissingTarget, nullptr };
}

std::pair<bool, std::wstring> IconService::ImportCustomIconToDataDir(
    const std::wstring& sourceFilePath,
    std::wstring& outError) {

    std::error_code ec;
    fs::path src(sourceFilePath);
    if (!fs::is_regular_file(src, ec)) {
        outError = L"Icon file not found.";
        return { false, L"" };
    }

    std::wstring ext = str::ToLower(src.extension().wstring());
    if (!IsSupportedExtension(ext)) {
        outError = L"Unsupported icon format (only png/jpg/webp/ico).";
        return { false, L"" };
    }

    std::vector<uint8_t> bytes;
    if (!ReadWholeFile(src, bytes)) {
        outError = L"Unable to read icon file.";
        return { false, L"" };
    }

    // 先解码校验图标未损坏
    DecodedBitmap testBmp = DecodeImageBytes(bytes.data(), bytes.size(), ext);
    if (!testBmp.IsValid()) {
        outError = L"File is corrupted or not a valid PNG/JPG/WebP/ICO image.";
        return { false, L"" };
    }

    const auto& paths = AppPaths::Instance();
    fs::path iconDir = paths.CustomIconDirectory();
    fs::create_directories(iconDir, ec);

    fs::path canonSrc = fs::weakly_canonical(src, ec);
    if (ec) { canonSrc = src.lexically_normal(); ec.clear(); }

    std::wstring iconDirPrefix = iconDir.wstring();
    if (!iconDirPrefix.empty() && iconDirPrefix.back() != L'\\') iconDirPrefix.push_back(L'\\');
    if (str::StartsWithIgnoreCase(canonSrc.wstring(), iconDirPrefix)) {
        fs::path rel = fs::relative(canonSrc, paths.BaseDirectory(), ec);
        return { true, rel.wstring() };
    }

    // SHA-256 短哈希命名，避免冲突并自动去重
    std::wstring hash = ComputeSha256HexLower(bytes.data(), bytes.size());
    std::wstring shortHash = hash.size() >= 10 ? hash.substr(0, 10) : str::GenerateGuidHex().substr(0, 10);
    std::wstring safeName = SanitizeFileName(src.stem().wstring());

    fs::path dest = iconDir / (safeName + L"_" + shortHash + ext);
    if (!fs::exists(dest, ec)) {
        std::ofstream ofs(dest, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            outError = L"Failed to save custom icon into data\\icon\\.";
            return { false, L"" };
        }
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    fs::path rel = fs::relative(dest, paths.BaseDirectory(), ec);
    return { true, rel.wstring() };
}

std::pair<int, uint64_t> IconService::CleanUnusedCustomIcons(const AppConfig& config) {
    const auto& paths = AppPaths::Instance();
    fs::path iconDir = paths.CustomIconDirectory();
    std::error_code ec;
    if (!fs::exists(iconDir, ec)) return { 0, 0 };

    // 收集所有当前配置中被引用的自定义图标规范路径
    std::set<std::wstring> usedLower;
    for (const auto& g : config.groups) {
        for (const auto& t : g.tools) {
            if (!t.useCustomIcon || t.customIconPath.empty()) continue;
            fs::path p(t.customIconPath);
            fs::path full = p.is_absolute() ? p.lexically_normal() : (paths.BaseDirectory() / p).lexically_normal();
            fs::path canon = fs::weakly_canonical(full, ec);
            if (!ec) full = canon; else ec.clear();
            usedLower.insert(str::ToLower(full.wstring()));
        }
    }

    int deleted = 0;
    uint64_t freed = 0;
    std::vector<fs::path> toDelete;

    for (const auto& entry : fs::recursive_directory_iterator(iconDir, ec)) {
        if (ec) { ec.clear(); continue; }
        if (!entry.is_regular_file(ec)) continue;
        fs::path canon = fs::weakly_canonical(entry.path(), ec);
        if (ec) { canon = entry.path().lexically_normal(); ec.clear(); }
        if (usedLower.find(str::ToLower(canon.wstring())) == usedLower.end()) {
            toDelete.push_back(canon);
        }
    }

    for (const auto& f : toDelete) {
        uint64_t sz = fs::file_size(f, ec);
        if (ec) { sz = 0; ec.clear(); }
        if (fs::remove(f, ec) && !ec) {
            deleted++;
            freed += sz;
        }
    }

    if (deleted > 0) {
        ClearD2DCache();
    }
    return { deleted, freed };
}

} // namespace pbox
