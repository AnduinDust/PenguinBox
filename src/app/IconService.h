#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Models.h"

namespace pbox {

/// 已解码的预乘 BGRA32 内存像素缓冲（线程安全、不锁定任何磁盘文件）。
struct DecodedBitmap {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> premulBgra; // stride = width * 4

    bool IsValid() const { return width > 0 && height > 0 && premulBgra.size() == static_cast<size_t>(width) * height * 4; }
};

/// 图标解析结果类型（用于 Direct2D 渲染区分真实位图或内置矢量图）。
enum class ResolvedIconKind {
    Bitmap,        // 真实位图（目标 Shell 图标或 PNG/JPG/WebP/ICO 自定义图标）
    UrlGlobe,      // URL 网址矢量地球图标
    BrokenCustom,  // 自定义图标缺失或损坏时的“损坏的图标”矢量警示图
    MissingTarget  // 目标文件/文件夹丢失时的占位矢量图标
};

struct ResolvedIcon {
    ResolvedIconKind kind = ResolvedIconKind::MissingTarget;
    ID2D1Bitmap* bitmap = nullptr; // 仅当 kind == Bitmap 时非空（生命周期由 IconService 缓存管理）
};

/**
 * 图标解码、Shell 图标提取、自定义图标导入（data\icon\）与冗余清理服务。
 *
 * 解码能力：
 * - PNG / JPG / JPEG / ICO：使用 Windows 原生 WIC（内存流解码，ICO 自动挑最高分辨率帧）；
 * - WebP：使用静态编译的 Google libwebp 解码器（Win10 20H2 / Server 2022 / WinPE 均 100% 原生支持）；
 * - 目标文件/文件夹图标：通过 SHGetFileInfoW + SHGetImageList(SHIL_EXTRALARGE 48×48) 提取高清系统图标。
 */
class IconService {
public:
    IconService();
    ~IconService() = default;

    /// 从内存字节解码 PNG / JPG / ICO（WIC）或 WebP（libwebp）。
    DecodedBitmap DecodeImageBytes(const uint8_t* data, size_t size, const std::wstring& extLower);

    /// 从软件内嵌 RCDATA 资源加载高清 512×512 PNG 纸箱小企鹅 Logo。
    ID2D1Bitmap* GetAppLogoBitmap(ID2D1RenderTarget* rt, HINSTANCE hInst, int resourceId);

    /// 获取某个工具快捷方式最终应显示的图标（自动缓存 Direct2D 位图）。
    ResolvedIcon ResolveToolIcon(ID2D1RenderTarget* rt, const ToolShortcut& tool);

    /// 预览图标（用于编辑工具弹窗实时预览）。
    ResolvedIcon ResolvePreviewIcon(ID2D1RenderTarget* rt, bool useCustomIcon, const std::wstring& customPath, const std::wstring& target);

    /// 将用户选择的外部自定义图标导入复制到 data\icon\ 并返回统一相对路径（SHA-256 去重命名）。
    std::pair<bool, std::wstring> ImportCustomIconToDataDir(const std::wstring& sourceFilePath, std::wstring& outError);

    /// 扫描 data\icon 目录，删除所有未被配置任何工具引用的自定义图标。返回 (删除个数, 释放字节数)。
    std::pair<int, uint64_t> CleanUnusedCustomIcons(const AppConfig& config);

    /// 清空全部 Direct2D 位图缓存（在 RenderTarget 重建或图标变更时调用）。
    void ClearD2DCache();

    /// 校验扩展名是否属于受支持的自定义图标格式（png / jpg / jpeg / webp / ico）。
    static bool IsSupportedExtension(const std::wstring& ext);

private:
    bool EnsureWic();
    DecodedBitmap DecodeWithWic(const uint8_t* data, size_t size, bool pickLargestIcoFrame);
    DecodedBitmap DecodeWebP(const uint8_t* data, size_t size);
    DecodedBitmap ExtractShellIcon(const std::wstring& fullPath, bool isDirectory);
    ID2D1Bitmap* UploadToD2D(ID2D1RenderTarget* rt, const DecodedBitmap& bmp);
    ID2D1Bitmap* LoadCustomIconCached(ID2D1RenderTarget* rt, const std::wstring& path);
    ID2D1Bitmap* LoadShellIconCached(ID2D1RenderTarget* rt, const std::wstring& fullPath, bool isDirectory);

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> appLogoBitmap_;
    std::map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>> bitmapCache_;
};

} // namespace pbox
