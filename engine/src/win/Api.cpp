// Exported C API: a thin, exception-safe wrapper around vgr::win::Engine.
#include "Engine.h"

#include <new>
#include <thread>

using vgr::win::Engine;

struct vgr_engine {
    Engine impl;
};

extern "C" {

VGR_API int32_t VGR_CALL vgr_api_version(void) { return VGR_API_VERSION; }

VGR_API vgr_engine* VGR_CALL vgr_create(void)
{
    try {
        return new vgr_engine();
    } catch (...) {
        return nullptr;
    }
}

VGR_API void VGR_CALL vgr_destroy(vgr_engine* e)
{
    try {
        delete e;
    } catch (...) {
    }
}

VGR_API int32_t VGR_CALL vgr_enum_devices(vgr_engine* e, int32_t flow, vgr_device_info* out, int32_t max)
{
    if (!e || !out || max <= 0) return -1;
    try { return e->impl.enumDevices(flow, out, max); } catch (...) { return -2; }
}

VGR_API int32_t VGR_CALL vgr_enum_processes(vgr_engine* e, vgr_process_info* out, int32_t max)
{
    if (!e || !out || max <= 0) return -1;
    try { return e->impl.enumProcesses(out, max); } catch (...) { return -2; }
}

VGR_API int32_t VGR_CALL vgr_set_source(vgr_engine* e, int32_t type, const wchar_t* device_id, uint32_t pid)
{
    if (!e) return -1;
    try { return e->impl.setSource(type, device_id, pid); } catch (...) { return -2; }
}

VGR_API int32_t VGR_CALL vgr_set_output(vgr_engine* e, const wchar_t* device_id)
{
    if (!e) return -1;
    try { return e->impl.setOutput(device_id); } catch (...) { return -2; }
}

VGR_API int32_t VGR_CALL vgr_start(vgr_engine* e)
{
    if (!e) return -1;
    try { return e->impl.start(); } catch (...) { return -2; }
}

VGR_API void VGR_CALL vgr_stop(vgr_engine* e)
{
    if (!e) return;
    try { e->impl.stop(); } catch (...) {}
}

VGR_API void VGR_CALL vgr_set_param(vgr_engine* e, int32_t id, float value)
{
    if (e) e->impl.params().set(id, value);
}

VGR_API float VGR_CALL vgr_get_param(vgr_engine* e, int32_t id) { return e ? e->impl.params().get(id) : 0.0f; }

VGR_API void VGR_CALL vgr_get_status(vgr_engine* e, vgr_status* out)
{
    if (!e || !out) return;
    try { e->impl.getStatus(out); } catch (...) {}
}

VGR_API int32_t VGR_CALL vgr_restore_muted_sessions(void)
{
    try {
        int32_t rc = -1;
        std::thread t([&] {
            vgr::win::CoInit com;
            vgr::win::ComPtr<IMMDeviceEnumerator> en;
            if (SUCCEEDED(CoCreateInstance(vgr::win::kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                           vgr::win::kIID_IMMDeviceEnumerator, en.putVoid()))) {
                vgr::win::SessionMuter::recoverFromPreviousRun(en.get());
                rc = 0;
            }
        });
        t.join();
        return rc;
    } catch (...) {
        return -2;
    }
}

} // extern "C"
