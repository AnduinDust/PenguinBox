#pragma once

#include "Models.h"
#include <string>

namespace pbox {

/**
 * 原生 C++ COM/WMI + 注册表 + Win32 本机物理硬件采集服务。
 *
 * 特点：
 * - 零外部进程依赖，直接通过 IWbemLocator / IWbemServices 查询本机硬件；
 * - 严格按硬件总线（PCI\、USB\、HDAUDIO\、INTELAUDIO\ 等）过滤，自动屏蔽虚拟网卡（Tailscale/VirtualBox/VPN/WAN Miniport/蓝牙 PAN）、
 *   虚拟显示适配器（ToDesk/GameViewer/OrayIddDriver）、虚拟磁盘（VHD）及虚拟声卡（Nahimic/Streaming Audio）；
 * - 读取注册表 64 位 HardwareInformation.qwMemorySize，解决 WMI AdapterRAM 超过 4 GB 溢出的经典问题。
 */
class HardwareInfoService {
public:
    /// 在工作线程中同步采集一次完整的本机物理硬件快照（调用方应确保在后台线程调用以免阻塞 UI）。
    static HardwareSnapshot CollectSync();

    /// 将硬件快照格式化为整洁易读的纯文本报告，供“复制摘要”按钮写入剪贴板。
    static std::wstring FormatAsPlainText(const HardwareSnapshot& snapshot);
};

} // namespace pbox
