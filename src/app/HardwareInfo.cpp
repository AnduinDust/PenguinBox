#include "HardwareInfo.h"
#include "DisplayScale.h"
#include "Localization.h"
#include "common/AppVersion.h"
#include "common/StringUtil.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <comdef.h>
#include <wbemidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace pbox {

namespace {

/// 单行 WMI 查询结果键值表（已转为宽字符串与 uint64_t 便于零风险访问）。
struct WmiRow {
    std::map<std::wstring, std::wstring> strVals;
    std::map<std::wstring, uint64_t> numVals;
    std::map<std::wstring, std::vector<uint16_t>> u16Arrays;

    std::wstring Str(const wchar_t* k) const {
        auto it = strVals.find(k);
        return it != strVals.end() ? it->second : L"";
    }
    bool TryNum(const wchar_t* k, uint64_t& out) const {
        auto it = numVals.find(k);
        if (it == numVals.end()) return false;
        out = it->second;
        return true;
    }
};

/// 轻量级 WMI 会话封装（自动初始化/释放，失败静默降级）。
class WmiSession {
public:
    bool Connect(const wchar_t* nsPath) {
        ComPtr<IWbemLocator> loc;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&loc)))) {
            return false;
        }
        _bstr_t ns(nsPath);
        if (FAILED(loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc_))) {
            return false;
        }
        CoSetProxyBlanket(
            svc_.Get(),
            RPC_C_AUTHN_WINNT,
            RPC_C_AUTHZ_NONE,
            nullptr,
            RPC_C_AUTHN_LEVEL_CALL,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE);
        return true;
    }

    std::vector<WmiRow> Query(const wchar_t* wql, const std::vector<const wchar_t*>& fields) const {
        std::vector<WmiRow> rows;
        if (!svc_) return rows;

        ComPtr<IEnumWbemClassObject> enumerator;
        if (FAILED(svc_->ExecQuery(_bstr_t(L"WQL"), _bstr_t(wql),
            WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &enumerator)) || !enumerator) {
            return rows;
        }

        while (true) {
            ComPtr<IWbemClassObject> obj;
            ULONG ret = 0;
            HRESULT hr = enumerator->Next(5000, 1, &obj, &ret);
            if (FAILED(hr) || ret == 0 || !obj) break;

            WmiRow row{};
            for (const wchar_t* field : fields) {
                VARIANT vt{};
                VariantInit(&vt);
                if (SUCCEEDED(obj->Get(field, 0, &vt, nullptr, nullptr))) {
                    ExtractVariant(row, field, vt);
                }
                VariantClear(&vt);
            }
            rows.push_back(std::move(row));
        }
        return rows;
    }

private:
    static void ExtractVariant(WmiRow& row, const wchar_t* key, const VARIANT& vt) {
        if (vt.vt == VT_NULL || vt.vt == VT_EMPTY) return;

        switch (vt.vt) {
            case VT_BSTR:
                if (vt.bstrVal) {
                    std::wstring s = str::Trim(vt.bstrVal);
                    row.strVals[key] = s;
                    // WMI 64 位整数常以字符串（VT_BSTR）形式返回，顺带尝试解析为 uint64_t
                    try {
                        size_t pos = 0;
                        uint64_t v = std::stoull(s, &pos);
                        if (pos == s.size()) row.numVals[key] = v;
                    } catch (...) {}
                }
                break;
            case VT_I1:  row.numVals[key] = static_cast<uint64_t>(std::max<int>(0, vt.cVal)); row.strVals[key] = std::to_wstring(vt.cVal); break;
            case VT_UI1: row.numVals[key] = vt.bVal; row.strVals[key] = std::to_wstring(vt.bVal); break;
            case VT_I2:  row.numVals[key] = static_cast<uint64_t>(std::max<int>(0, vt.iVal)); row.strVals[key] = std::to_wstring(vt.iVal); break;
            case VT_UI2: row.numVals[key] = vt.uiVal; row.strVals[key] = std::to_wstring(vt.uiVal); break;
            case VT_I4:  row.numVals[key] = static_cast<uint64_t>(std::max<long>(0, vt.lVal)); row.strVals[key] = std::to_wstring(vt.lVal); break;
            case VT_UI4: row.numVals[key] = vt.ulVal; row.strVals[key] = std::to_wstring(vt.ulVal); break;
            case VT_I8:  row.numVals[key] = static_cast<uint64_t>(std::max<LONGLONG>(0, vt.llVal)); row.strVals[key] = std::to_wstring(vt.llVal); break;
            case VT_UI8: row.numVals[key] = vt.ullVal; row.strVals[key] = std::to_wstring(vt.ullVal); break;
            case VT_BOOL:
                row.numVals[key] = (vt.boolVal != VARIANT_FALSE) ? 1 : 0;
                row.strVals[key] = (vt.boolVal != VARIANT_FALSE) ? L"True" : L"False";
                break;
            default:
                if ((vt.vt & VT_ARRAY) && vt.parray) {
                    SAFEARRAY* sa = vt.parray;
                    LONG lb = 0, ub = -1;
                    if (SUCCEEDED(SafeArrayGetLBound(sa, 1, &lb)) && SUCCEEDED(SafeArrayGetUBound(sa, 1, &ub)) && ub >= lb) {
                        std::vector<uint16_t> arr;
                        arr.reserve(static_cast<size_t>(ub - lb + 1));
                        for (LONG idx = lb; idx <= ub; ++idx) {
                            LONG val32 = 0;
                            uint16_t val16 = 0;
                            if ((vt.vt & VT_TYPEMASK) == VT_I4 || (vt.vt & VT_TYPEMASK) == VT_UI4) {
                                if (SUCCEEDED(SafeArrayGetElement(sa, &idx, &val32))) arr.push_back(static_cast<uint16_t>(val32));
                            } else if ((vt.vt & VT_TYPEMASK) == VT_UI2 || (vt.vt & VT_TYPEMASK) == VT_I2) {
                                if (SUCCEEDED(SafeArrayGetElement(sa, &idx, &val16))) arr.push_back(val16);
                            }
                        }
                        row.u16Arrays[key] = std::move(arr);
                    }
                }
                break;
        }
    }

    ComPtr<IWbemServices> svc_;
};

void AddProp(std::vector<HardwareProperty>& props, const char* key, const std::wstring& val) {
    std::wstring trimmed = str::Trim(val);
    if (!trimmed.empty()) {
        props.push_back(HardwareProperty{ key, std::move(trimmed) });
    }
}

std::wstring FormatFixed(double val, int decimals) {
    std::wostringstream oss;
    oss << std::fixed << std::setprecision(decimals) << val;
    return oss.str();
}

std::wstring FormatStorageSize(uint64_t bytes) {
    double tb = bytes / (1024.0 * 1024.0 * 1024.0 * 1024.0);
    if (tb >= 1.0) return FormatFixed(tb, 2) + L" TB";
    double gb = bytes / (1024.0 * 1024.0 * 1024.0);
    if (gb >= 1.0) return FormatFixed(gb, 1) + L" GB";
    return std::to_wstring(bytes / (1024ULL * 1024ULL)) + L" MB";
}

/// 将 WMI DMTF 日期字符串（YYYYMMDD...）格式化为 YYYY-MM-DD。
std::wstring FormatWmiDate(const std::wstring& dmtf) {
    if (dmtf.size() >= 8) {
        return dmtf.substr(0, 4) + L"-" + dmtf.substr(4, 2) + L"-" + dmtf.substr(6, 2);
    }
    return {};
}

std::wstring DecodeMemoryType(uint64_t smbios, uint64_t legacy) {
    uint64_t code = smbios > 0 ? smbios : legacy;
    switch (code) {
        case 20: return L"DDR";
        case 21: return L"DDR2";
        case 24: return L"DDR3";
        case 26: return L"DDR4";
        case 27: return L"LPDDR";
        case 28: return L"LPDDR2";
        case 29: return L"LPDDR3";
        case 30: return L"LPDDR4";
        case 34: return L"DDR5";
        case 35: return L"LPDDR5";
        default: return L"";
    }
}

std::wstring DecodeAsciiU16(const std::vector<uint16_t>& arr) {
    std::wstring out;
    for (uint16_t u : arr) {
        if (u == 0) break;
        if (u >= 32 && u <= 126) out.push_back(static_cast<wchar_t>(u));
    }
    return str::Trim(out);
}

// ==================== 物理硬件总线判定过滤 ====================

bool ContainsAnyBlocked(const std::wstring& text, const std::vector<const wchar_t*>& words) {
    for (const wchar_t* w : words) {
        if (str::ContainsIgnoreCase(text, w)) return true;
    }
    return false;
}

bool IsPhysicalNetworkAdapter(const std::wstring& name, const std::wstring& pnp) {
    if (name.empty() || pnp.empty()) return false;
    bool onBus = str::StartsWithIgnoreCase(pnp, L"PCI\\") || str::StartsWithIgnoreCase(pnp, L"USB\\");
    if (!onBus) return false;
    static const std::vector<const wchar_t*> kBlocked = {
        L"Virtual", L"Wi-Fi Direct", L"Hyper-V", L"vEthernet", L"VMware", L"VirtualBox",
        L"TAP-", L"Wintun", L"WireGuard", L"OpenVPN", L"Tailscale", L"ZeroTier",
        L"Miniport", L"Loopback", L"Kernel Debug", L"VPN", L"Bluetooth", L"Clash", L"Mihomo"
    };
    return !ContainsAnyBlocked(name, kBlocked);
}

bool IsPhysicalGpu(const std::wstring& name, const std::wstring& pnp) {
    if (name.empty() || pnp.empty()) return false;
    if (!str::StartsWithIgnoreCase(pnp, L"PCI\\")) return false;
    static const std::vector<const wchar_t*> kBlocked = {
        L"Virtual", L"Basic Display", L"IddSample", L"OrayIdd", L"ToDesk", L"GameViewer",
        L"Parsec", L"Spacedesk", L"Citrix", L"Remote", L"Mirror", L"LuminonCore", L"Sunshine"
    };
    return !ContainsAnyBlocked(name, kBlocked);
}

bool IsPhysicalDisk(const std::wstring& model, const std::wstring& pnp) {
    if (str::StartsWithIgnoreCase(pnp, L"ROOT\\") || str::StartsWithIgnoreCase(pnp, L"SWD\\")) {
        return false;
    }
    static const std::vector<const wchar_t*> kBlocked = {
        L"Virtual Disk", L"Msft Virtual", L"VEN_MSFT&PROD_VIRTUAL", L"VHD", L"File-Backed", L"RAMDisk", L"Virtual HD"
    };
    return !ContainsAnyBlocked(model, kBlocked) && !ContainsAnyBlocked(pnp, kBlocked);
}

bool IsPhysicalAudioDevice(const std::wstring& name, const std::wstring& pnp) {
    if (name.empty() || pnp.empty()) return false;
    bool onBus = str::StartsWithIgnoreCase(pnp, L"HDAUDIO\\") ||
                 str::StartsWithIgnoreCase(pnp, L"PCI\\") ||
                 str::StartsWithIgnoreCase(pnp, L"USB\\") ||
                 str::StartsWithIgnoreCase(pnp, L"INTELAUDIO\\") ||
                 str::StartsWithIgnoreCase(pnp, L"ACP\\");
    if (!onBus) return false;
    static const std::vector<const wchar_t*> kBlocked = {
        L"Virtual", L"VB-Audio", L"VoiceMeeter", L"Streaming Audio", L"Nahimic",
        L"Mirroring", L"Parsec", L"ToDesk", L"Sunlogin", L"Remote Audio", L"Steam Streaming", L"Oculus"
    };
    return !ContainsAnyBlocked(name, kBlocked);
}

/// 从注册表显示适配器类键读取 64 位 HardwareInformation.qwMemorySize，修正 >4 GB 大显存显卡读数。
std::map<std::wstring, uint64_t> ReadGpu64BitVramMap() {
    std::map<std::wstring, uint64_t> out;
    HKEY hBase = nullptr;
    const wchar_t* kPath = L"SYSTEM\\ControlSet001\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kPath, 0, KEY_READ, &hBase) != ERROR_SUCCESS) {
        return out;
    }

    for (DWORD i = 0;; ++i) {
        wchar_t subName[64]{};
        DWORD subLen = 64;
        if (RegEnumKeyExW(hBase, i, subName, &subLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (subLen != 4) continue;

        HKEY hSub = nullptr;
        if (RegOpenKeyExW(hBase, subName, 0, KEY_READ, &hSub) != ERROR_SUCCESS) continue;

        wchar_t descBuf[256]{};
        DWORD descSz = sizeof(descBuf);
        if (RegQueryValueExW(hSub, L"DriverDesc", nullptr, nullptr, reinterpret_cast<LPBYTE>(descBuf), &descSz) == ERROR_SUCCESS) {
            std::wstring desc = str::ToLower(str::Trim(descBuf));
            uint64_t vram = 0;
            DWORD qwSz = sizeof(vram);
            DWORD type = 0;
            if (RegQueryValueExW(hSub, L"HardwareInformation.qwMemorySize", nullptr, &type, reinterpret_cast<LPBYTE>(&vram), &qwSz) == ERROR_SUCCESS && vram > 0) {
                out[desc] = vram;
            } else {
                BYTE raw[8]{};
                DWORD rawSz = sizeof(raw);
                if (RegQueryValueExW(hSub, L"HardwareInformation.MemorySize", nullptr, &type, raw, &rawSz) == ERROR_SUCCESS) {
                    if (rawSz >= 8) {
                        uint64_t q = *reinterpret_cast<uint64_t*>(raw);
                        if (q > 0) out[desc] = q;
                    } else if (rawSz >= 4) {
                        uint32_t d = *reinterpret_cast<uint32_t*>(raw);
                        if (d > 0) out[desc] = d;
                    }
                }
            }
        }
        RegCloseKey(hSub);
    }
    RegCloseKey(hBase);
    return out;
}

/// 获取当前格式化时间戳 YYYY-MM-DD HH:MM:SS。
std::wstring CurrentTimeString() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[32]{};
    swprintf_s(buf, L"%04u-%02u-%02u %02u:%02u:%02u",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

} // namespace

HardwareSnapshot HardwareInfoService::CollectSync() {
    HardwareSnapshot snap{};
    snap.collectedTimeStr = CurrentTimeString();

    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool shouldUninit = SUCCEEDED(coHr);

    WmiSession cimv2;
    cimv2.Connect(L"ROOT\\CIMV2");

    // 1. 操作系统与整机
    {
        HardwareCategory cat{ "hw.category.os", "os", {} };
        HardwareEntry e{};
        auto osRows = cimv2.Query(L"SELECT Caption, Version, BuildNumber, OSArchitecture FROM Win32_OperatingSystem",
            { L"Caption", L"Version", L"BuildNumber", L"OSArchitecture" });
        if (!osRows.empty()) {
            e.header = osRows[0].Str(L"Caption");
            AddProp(e.properties, "hw.prop.os_name", e.header);
            AddProp(e.properties, "hw.prop.os_build", osRows[0].Str(L"Version") + L" (Build " + osRows[0].Str(L"BuildNumber") + L")");
            AddProp(e.properties, "hw.prop.os_arch", osRows[0].Str(L"OSArchitecture"));
        }
        if (e.header.empty()) e.header = L"Microsoft Windows";

        // 系统运行时长（GetTickCount64 精准可靠）
        uint64_t secs = GetTickCount64() / 1000ULL;
        uint64_t days = secs / 86400ULL;
        uint64_t hours = (secs % 86400ULL) / 3600ULL;
        uint64_t mins = (secs % 3600ULL) / 60ULL;
        AddProp(e.properties, "hw.prop.uptime", std::to_wstring(days) + L"d " + std::to_wstring(hours) + L"h " + std::to_wstring(mins) + L"m");

        wchar_t compBuf[MAX_COMPUTERNAME_LENGTH + 1]{};
        DWORD compLen = MAX_COMPUTERNAME_LENGTH + 1;
        if (GetComputerNameW(compBuf, &compLen)) {
            AddProp(e.properties, "hw.prop.computer_name", compBuf);
        }

        auto csRows = cimv2.Query(L"SELECT Manufacturer, Model FROM Win32_ComputerSystem", { L"Manufacturer", L"Model" });
        if (!csRows.empty()) {
            AddProp(e.properties, "hw.prop.system_model", str::Trim(csRows[0].Str(L"Manufacturer") + L" " + csRows[0].Str(L"Model")));
        }

        cat.entries.push_back(std::move(e));
        snap.categories.push_back(std::move(cat));
    }

    // 2. 处理器 (CPU)
    {
        HardwareCategory cat{ "hw.category.cpu", "cpu", {} };
        auto rows = cimv2.Query(
            L"SELECT Name, NumberOfCores, NumberOfLogicalProcessors, MaxClockSpeed, L2CacheSize, L3CacheSize, SocketDesignation FROM Win32_Processor",
            { L"Name", L"NumberOfCores", L"NumberOfLogicalProcessors", L"MaxClockSpeed", L"L2CacheSize", L"L3CacheSize", L"SocketDesignation" });
        for (const auto& r : rows) {
            HardwareEntry e{};
            e.header = r.Str(L"Name");
            if (e.header.empty()) e.header = L"CPU";
            std::wstring cores = r.Str(L"NumberOfCores");
            std::wstring threads = r.Str(L"NumberOfLogicalProcessors");
            if (!cores.empty() || !threads.empty()) {
                AddProp(e.properties, "hw.prop.cores_threads", cores + L" / " + threads);
            }
            uint64_t mhz = 0;
            if (r.TryNum(L"MaxClockSpeed", mhz) && mhz > 0) {
                AddProp(e.properties, "hw.prop.base_clock", FormatFixed(mhz / 1000.0, 2) + L" GHz (" + std::to_wstring(mhz) + L" MHz)");
            }
            uint64_t l2 = 0, l3 = 0;
            r.TryNum(L"L2CacheSize", l2);
            r.TryNum(L"L3CacheSize", l3);
            if (l2 > 0 || l3 > 0) {
                auto fmtKb = [](uint64_t kb) { return kb >= 1024 ? FormatFixed(kb / 1024.0, 1) + L" MB" : std::to_wstring(kb) + L" KB"; };
                AddProp(e.properties, "hw.prop.cache", fmtKb(l2) + L" / " + fmtKb(l3));
            }
            AddProp(e.properties, "hw.prop.socket", r.Str(L"SocketDesignation"));
            cat.entries.push_back(std::move(e));
        }
        if (!cat.entries.empty()) snap.categories.push_back(std::move(cat));
    }

    // 3. 主板与 BIOS
    {
        HardwareCategory cat{ "hw.category.motherboard", "mb", {} };
        HardwareEntry e{};
        auto bbRows = cimv2.Query(L"SELECT Manufacturer, Product, Version FROM Win32_BaseBoard", { L"Manufacturer", L"Product", L"Version" });
        if (!bbRows.empty()) {
            std::wstring mfr = bbRows[0].Str(L"Manufacturer");
            std::wstring prod = bbRows[0].Str(L"Product");
            e.header = str::Trim(mfr + L" " + prod);
            AddProp(e.properties, "hw.prop.manufacturer", mfr);
            AddProp(e.properties, "hw.prop.model", prod);
            AddProp(e.properties, "hw.prop.version", bbRows[0].Str(L"Version"));
        }
        auto biosRows = cimv2.Query(L"SELECT Manufacturer, SMBIOSBIOSVersion, ReleaseDate FROM Win32_BIOS",
            { L"Manufacturer", L"SMBIOSBIOSVersion", L"ReleaseDate" });
        if (!biosRows.empty()) {
            AddProp(e.properties, "hw.prop.bios", str::Trim(biosRows[0].Str(L"Manufacturer") + L" " + biosRows[0].Str(L"SMBIOSBIOSVersion")));
            AddProp(e.properties, "hw.prop.bios_date", FormatWmiDate(biosRows[0].Str(L"ReleaseDate")));
        }
        if (!e.header.empty() || !e.properties.empty()) {
            if (e.header.empty()) e.header = L"Motherboard";
            cat.entries.push_back(std::move(e));
            snap.categories.push_back(std::move(cat));
        }
    }

    // 4. 内存 (RAM)
    {
        HardwareCategory cat{ "hw.category.memory", "ram", {} };
        MEMORYSTATUSEX ms{ sizeof(ms) };
        uint64_t totalMemBytes = 0;
        if (GlobalMemoryStatusEx(&ms)) totalMemBytes = ms.ullTotalPhys;

        auto dimms = cimv2.Query(
            L"SELECT Capacity, Speed, ConfiguredClockSpeed, Manufacturer, PartNumber, SerialNumber, BankLabel, DeviceLocator, SMBIOSMemoryType, MemoryType FROM Win32_PhysicalMemory",
            { L"Capacity", L"Speed", L"ConfiguredClockSpeed", L"Manufacturer", L"PartNumber", L"SerialNumber", L"BankLabel", L"DeviceLocator", L"SMBIOSMemoryType", L"MemoryType" });

        uint64_t sumDimm = 0;
        int idx = 0;
        for (const auto& r : dimms) {
            ++idx;
            uint64_t cap = 0;
            r.TryNum(L"Capacity", cap);
            sumDimm += cap;

            uint64_t smbios = 0, legacy = 0, cfgSpd = 0, ratedSpd = 0;
            r.TryNum(L"SMBIOSMemoryType", smbios);
            r.TryNum(L"MemoryType", legacy);
            r.TryNum(L"ConfiguredClockSpeed", cfgSpd);
            r.TryNum(L"Speed", ratedSpd);
            uint64_t spd = cfgSpd > 0 ? cfgSpd : ratedSpd;

            std::wstring capStr = cap > 0 ? FormatFixed(cap / (1024.0 * 1024.0 * 1024.0), 1) + L" GB" : L"-";
            std::wstring memType = DecodeMemoryType(smbios, legacy);
            std::wstring mfr = r.Str(L"Manufacturer");

            HardwareEntry e{};
            e.header = L"#" + std::to_wstring(idx) + L"  " + str::Trim(capStr + L" " + memType);
            if (!mfr.empty() && !str::EqualsIgnoreCase(mfr, L"Unknown")) {
                e.header += L" (" + mfr + L")";
            }
            AddProp(e.properties, "hw.prop.capacity", capStr);
            if (spd > 0) AddProp(e.properties, "hw.prop.speed", std::to_wstring(spd) + L" MT/s");
            AddProp(e.properties, "hw.prop.mem_type", memType);

            // 合并通道号 BankLabel 与槽位名 DeviceLocator（AMD/双通道主板常在每个通道均命名为 DIMM 0）
            std::wstring bank = r.Str(L"BankLabel");
            std::wstring devLoc = r.Str(L"DeviceLocator");
            std::wstring slotStr;
            if (!bank.empty() && !devLoc.empty() && !str::EqualsIgnoreCase(bank, devLoc)) {
                slotStr = bank + L" / " + devLoc;
            } else {
                slotStr = !devLoc.empty() ? devLoc : bank;
            }
            AddProp(e.properties, "hw.prop.slot", slotStr);
            AddProp(e.properties, "hw.prop.part_number", r.Str(L"PartNumber"));

            std::wstring serial = r.Str(L"SerialNumber");
            if (!serial.empty() && !str::EqualsIgnoreCase(serial, L"Unknown") &&
                !str::EqualsIgnoreCase(serial, L"None") && !str::EqualsIgnoreCase(serial, L"00000000")) {
                AddProp(e.properties, "hw.prop.serial_number", serial);
            }
            cat.entries.push_back(std::move(e));
        }

        uint64_t finalTotal = sumDimm > 0 ? sumDimm : totalMemBytes;
        if (finalTotal > 0) {
            HardwareEntry summary{};
            // 仅保留本地化的“物理内存总计”一行，避免与英文 "Total" 标题重复显示
            AddProp(summary.properties, "hw.prop.total_memory", FormatFixed(finalTotal / (1024.0 * 1024.0 * 1024.0), 2) + L" GB");
            cat.entries.insert(cat.entries.begin(), std::move(summary));
        }
        if (!cat.entries.empty()) snap.categories.push_back(std::move(cat));
    }

    // 5. 物理显卡 (GPU，仅 PCI 总线 + 64 位显存修正)
    {
        HardwareCategory cat{ "hw.category.gpu", "gpu", {} };
        auto regVram = ReadGpu64BitVramMap();
        auto rows = cimv2.Query(
            L"SELECT Name, AdapterRAM, DriverVersion, CurrentHorizontalResolution, CurrentVerticalResolution, CurrentRefreshRate, PNPDeviceID FROM Win32_VideoController",
            { L"Name", L"AdapterRAM", L"DriverVersion", L"CurrentHorizontalResolution", L"CurrentVerticalResolution", L"CurrentRefreshRate", L"PNPDeviceID" });

        for (const auto& r : rows) {
            std::wstring name = r.Str(L"Name");
            std::wstring pnp = r.Str(L"PNPDeviceID");
            if (!IsPhysicalGpu(name, pnp)) continue;

            HardwareEntry e{};
            e.header = name;

            uint64_t vram = 0;
            auto it = regVram.find(str::ToLower(name));
            if (it != regVram.end() && it->second > 0) {
                vram = it->second;
            } else {
                r.TryNum(L"AdapterRAM", vram);
            }
            if (vram > 0) {
                double gb = vram / (1024.0 * 1024.0 * 1024.0);
                AddProp(e.properties, "hw.prop.vram", gb >= 1.0 ? FormatFixed(gb, 2) + L" GB" : std::to_wstring(vram / (1024ULL * 1024ULL)) + L" MB");
            }
            AddProp(e.properties, "hw.prop.driver_version", r.Str(L"DriverVersion"));

            uint64_t w = 0, h = 0, hz = 0;
            r.TryNum(L"CurrentHorizontalResolution", w);
            r.TryNum(L"CurrentVerticalResolution", h);
            r.TryNum(L"CurrentRefreshRate", hz);
            if (w > 0 && h > 0) {
                std::wstring res = std::to_wstring(w) + L" × " + std::to_wstring(h);
                if (hz > 0) res += L" @ " + std::to_wstring(hz) + L" Hz";
                AddProp(e.properties, "hw.prop.resolution", res);
            }
            cat.entries.push_back(std::move(e));
        }
        if (!cat.entries.empty()) snap.categories.push_back(std::move(cat));
    }

    // 6. 物理存储设备（仅列出物理硬盘/SSD/外置物理存储，不罗列逻辑分区盘符）
    {
        HardwareCategory cat{ "hw.category.disk", "disk", {} };
        auto rows = cimv2.Query(
            L"SELECT Model, Size, InterfaceType, MediaType, Partitions, PNPDeviceID FROM Win32_DiskDrive",
            { L"Model", L"Size", L"InterfaceType", L"MediaType", L"Partitions", L"PNPDeviceID" });

        for (const auto& r : rows) {
            std::wstring model = r.Str(L"Model");
            std::wstring pnp = r.Str(L"PNPDeviceID");
            if (model.empty() || !IsPhysicalDisk(model, pnp)) continue;

            HardwareEntry e{};
            e.header = model;
            uint64_t sz = 0;
            if (r.TryNum(L"Size", sz) && sz > 0) AddProp(e.properties, "hw.prop.capacity", FormatStorageSize(sz));
            std::wstring iface = r.Str(L"InterfaceType");
            if (str::ContainsIgnoreCase(pnp, L"NVME")) iface = L"NVMe";
            AddProp(e.properties, "hw.prop.interface", iface);
            AddProp(e.properties, "hw.prop.media_type", r.Str(L"MediaType"));
            AddProp(e.properties, "hw.prop.partitions", r.Str(L"Partitions"));
            cat.entries.push_back(std::move(e));
        }

        if (!cat.entries.empty()) snap.categories.push_back(std::move(cat));
    }

    // 7. 显示器（解析 EDID 友好型号）
    {
        HardwareCategory cat{ "hw.category.monitor", "monitor", {} };
        WmiSession rootWmi;
        if (rootWmi.Connect(L"ROOT\\WMI")) {
            auto mRows = rootWmi.Query(L"SELECT ManufacturerName, UserFriendlyName FROM WmiMonitorID",
                { L"ManufacturerName", L"UserFriendlyName" });
            for (const auto& r : mRows) {
                std::wstring friendly, mfr;
                auto itF = r.u16Arrays.find(L"UserFriendlyName");
                if (itF != r.u16Arrays.end()) friendly = DecodeAsciiU16(itF->second);
                auto itM = r.u16Arrays.find(L"ManufacturerName");
                if (itM != r.u16Arrays.end()) mfr = DecodeAsciiU16(itM->second);
                std::wstring hdr = !friendly.empty() ? friendly : mfr;
                if (hdr.empty()) continue;

                HardwareEntry e{};
                e.header = hdr;
                AddProp(e.properties, "hw.prop.manufacturer", mfr);
                cat.entries.push_back(std::move(e));
            }
        }
        if (cat.entries.empty()) {
            HardwareEntry e{};
            e.header = L"Primary Display";
            AddProp(e.properties, "hw.prop.display_size", DisplayScale::GetPrimaryMonitorSummary());
            cat.entries.push_back(std::move(e));
        } else {
            AddProp(cat.entries[0].properties, "hw.prop.display_size", DisplayScale::GetPrimaryMonitorSummary());
        }
        snap.categories.push_back(std::move(cat));
    }

    // 8. 物理网络适配器（仅 PCI\ / USB\ 总线，结合 iphlpapi 读取实时速率与 IPv4）
    {
        HardwareCategory cat{ "hw.category.network", "net", {} };
        struct PhysNic { std::wstring name; std::wstring mac; };
        std::map<std::wstring, PhysNic> physByGuid;
        std::set<std::wstring> physNames;

        auto nicRows = cimv2.Query(
            L"SELECT Name, GUID, MACAddress, PNPDeviceID FROM Win32_NetworkAdapter WHERE PhysicalAdapter = TRUE",
            { L"Name", L"GUID", L"MACAddress", L"PNPDeviceID" });
        for (const auto& r : nicRows) {
            std::wstring name = r.Str(L"Name");
            std::wstring pnp = r.Str(L"PNPDeviceID");
            if (!IsPhysicalNetworkAdapter(name, pnp)) continue;

            std::wstring guid = str::ToLower(r.Str(L"GUID"));
            std::wstring mac = r.Str(L"MACAddress");
            if (!guid.empty()) physByGuid[guid] = PhysNic{ name, mac };
            physNames.insert(str::ToLower(name));
        }

        ULONG bufLen = 64 * 1024;
        std::vector<uint8_t> addrBuf(bufLen);
        std::set<std::wstring> matchedGuids;

        ULONG ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, nullptr,
            reinterpret_cast<IP_ADAPTER_ADDRESSES*>(addrBuf.data()), &bufLen);
        if (ret == ERROR_BUFFER_OVERFLOW && bufLen > 0) {
            addrBuf.resize(bufLen);
            ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, nullptr,
                reinterpret_cast<IP_ADAPTER_ADDRESSES*>(addrBuf.data()), &bufLen);
        }

        if (ret == ERROR_SUCCESS) {
            for (auto* aa = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(addrBuf.data()); aa; aa = aa->Next) {
                std::wstring guid = aa->AdapterName ? str::ToLower(str::Utf8ToWide(aa->AdapterName)) : L"";
                std::wstring desc = aa->Description ? str::Trim(aa->Description) : L"";
                std::wstring friendly = aa->FriendlyName ? str::Trim(aa->FriendlyName) : L"";

                bool isPhys = (!guid.empty() && physByGuid.count(guid)) ||
                              (!desc.empty() && physNames.count(str::ToLower(desc)));
                if (!isPhys) continue;
                if (!guid.empty()) matchedGuids.insert(guid);

                HardwareEntry e{};
                e.header = friendly.empty() ? desc : (desc + L" (" + friendly + L")");

                std::wstring typeStr = (aa->IfType == IF_TYPE_IEEE80211) ? L"Wi-Fi" : L"Ethernet";
                AddProp(e.properties, "hw.prop.adapter_type", typeStr);
                AddProp(e.properties, "hw.prop.status", (aa->OperStatus == IfOperStatusUp) ? L"Up" : L"Down");

                if (aa->OperStatus == IfOperStatusUp && aa->TransmitLinkSpeed > 0 && aa->TransmitLinkSpeed < (~0ULL)) {
                    uint64_t bps = aa->TransmitLinkSpeed;
                    std::wstring spd = bps >= 1000000000ULL
                        ? FormatFixed(bps / 1000000000.0, 1) + L" Gbps"
                        : std::to_wstring(bps / 1000000ULL) + L" Mbps";
                    AddProp(e.properties, "hw.prop.link_speed", spd);
                }

                if (aa->PhysicalAddressLength > 0) {
                    std::wostringstream macOss;
                    for (ULONG i = 0; i < aa->PhysicalAddressLength; ++i) {
                        if (i > 0) macOss << L'-';
                        macOss << std::uppercase << std::hex << std::setw(2) << std::setfill(L'0') << static_cast<int>(aa->PhysicalAddress[i]);
                    }
                    AddProp(e.properties, "hw.prop.mac_address", macOss.str());
                }

                for (auto* ua = aa->FirstUnicastAddress; ua; ua = ua->Next) {
                    if (ua->Address.lpSockaddr && ua->Address.lpSockaddr->sa_family == AF_INET) {
                        wchar_t ipBuf[64]{};
                        auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
                        if (InetNtopW(AF_INET, &sin->sin_addr, ipBuf, 64)) {
                            AddProp(e.properties, "hw.prop.ip_address", ipBuf);
                            break;
                        }
                    }
                }
                cat.entries.push_back(std::move(e));
            }
        }

        // 补齐系统中处于禁用状态的物理网卡
        for (const auto& kv : physByGuid) {
            if (matchedGuids.count(kv.first)) continue;
            HardwareEntry e{};
            e.header = kv.second.name;
            if (!kv.second.mac.empty()) {
                AddProp(e.properties, "hw.prop.mac_address", str::ReplaceAll(kv.second.mac, L":", L"-"));
            }
            cat.entries.push_back(std::move(e));
        }

        if (!cat.entries.empty()) snap.categories.push_back(std::move(cat));
    }

    // 9. 物理音频设备（仅 HDAUDIO\ / PCI\ / USB\ / INTELAUDIO\ / ACP\）
    {
        HardwareCategory cat{ "hw.category.audio", "audio", {} };
        auto rows = cimv2.Query(L"SELECT Name, Manufacturer, Status, PNPDeviceID FROM Win32_SoundDevice",
            { L"Name", L"Manufacturer", L"Status", L"PNPDeviceID" });
        for (const auto& r : rows) {
            std::wstring name = r.Str(L"Name");
            std::wstring pnp = r.Str(L"PNPDeviceID");
            if (!IsPhysicalAudioDevice(name, pnp)) continue;

            HardwareEntry e{};
            e.header = name;
            AddProp(e.properties, "hw.prop.manufacturer", r.Str(L"Manufacturer"));
            AddProp(e.properties, "hw.prop.status", r.Str(L"Status"));
            cat.entries.push_back(std::move(e));
        }
        if (!cat.entries.empty()) snap.categories.push_back(std::move(cat));
    }

    // 10. 电池（仅在笔记本或带电池设备上显示）
    {
        HardwareCategory cat{ "hw.category.battery", "battery", {} };
        auto rows = cimv2.Query(L"SELECT Name, EstimatedChargeRemaining, Status FROM Win32_Battery",
            { L"Name", L"EstimatedChargeRemaining", L"Status" });
        for (const auto& r : rows) {
            HardwareEntry e{};
            e.header = r.Str(L"Name").empty() ? L"Battery" : r.Str(L"Name");
            uint64_t pct = 0;
            if (r.TryNum(L"EstimatedChargeRemaining", pct)) {
                AddProp(e.properties, "hw.prop.charge", std::to_wstring(pct) + L"%");
            }
            AddProp(e.properties, "hw.prop.status", r.Str(L"Status"));
            cat.entries.push_back(std::move(e));
        }
        if (!cat.entries.empty()) snap.categories.push_back(std::move(cat));
    }

    if (shouldUninit) CoUninitialize();
    return snap;
}

std::wstring HardwareInfoService::FormatAsPlainText(const HardwareSnapshot& snapshot) {
    const auto& loc = LocalizationService::Instance();
    std::wostringstream oss;
    oss << L"=== " << AppVersion::kAppNameW << L" " << AppVersion::kDisplayW << L" - " << loc.Get("hw.title") << L" ===\r\n";
    oss << loc.Format("hw.last_updated", { snapshot.collectedTimeStr }) << L"\r\n\r\n";

    for (const auto& cat : snapshot.categories) {
        oss << L"[" << loc.Get(cat.titleKey) << L"]\r\n";
        for (const auto& entry : cat.entries) {
            if (!entry.header.empty()) {
                oss << L"  • " << entry.header << L"\r\n";
            }
            for (const auto& p : entry.properties) {
                oss << (entry.header.empty() ? L"  • " : L"      ") << loc.Get(p.labelKey) << L": " << p.value << L"\r\n";
            }
        }
        oss << L"\r\n";
    }
    return oss.str();
}

} // namespace pbox
