#pragma once

#include "ComUtil.h"
#include "../../include/vgr/vgr_api.h"

#include <string>
#include <vector>

namespace vgr::win {

struct DeviceEntry {
    std::wstring id;
    std::wstring name;
    bool isDefault = false;
    bool isBluetooth = false;
};

struct ProcessEntry {
    DWORD pid = 0;
    bool active = false;
    std::wstring name;
};

// All functions require COM to be initialized (MTA) on the calling thread.
std::vector<DeviceEntry> listDevices(IMMDeviceEnumerator* en, EDataFlow flow);
std::wstring defaultDeviceId(IMMDeviceEnumerator* en, EDataFlow flow);
std::wstring deviceName(IMMDeviceEnumerator* en, const std::wstring& id);
bool deviceIsActive(IMMDeviceEnumerator* en, const std::wstring& id);
std::vector<ProcessEntry> listAudioProcesses(IMMDeviceEnumerator* en);

} // namespace vgr::win
