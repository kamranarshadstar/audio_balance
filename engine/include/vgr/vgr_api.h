/*
 * VocalRider engine - C API.
 *
 * All functions are safe to call from any non-real-time thread (UI thread, worker threads).
 * Parameter setters only store atomics; they never block the audio threads.
 * Strings are UTF-16 (wchar_t on Windows) so they map directly to .NET strings.
 */
#ifndef VGR_API_H
#define VGR_API_H

#include <stdint.h>
#include <wchar.h>

#ifdef _WIN32
#  ifdef VGR_BUILDING_DLL
#    define VGR_API __declspec(dllexport)
#  else
#    define VGR_API __declspec(dllimport)
#  endif
#  define VGR_CALL __cdecl
#else
#  define VGR_API
#  define VGR_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VGR_API_VERSION 2
#define VGR_STR_LEN 256

/* ---- Parameters (ids are stable: the UI mirrors them) ---------------------------------- */
enum vgr_param {
    VGR_P_MODE = 0,            /* 0 = static target level, 1 = relative to backing music   */
    VGR_P_TARGET_LUFS = 1,     /* static target for the vocal, LUFS (momentary-style)        */
    VGR_P_REL_OFFSET_DB = 2,   /* relative mode: vocal level above backing, dB               */
    VGR_P_MAX_BOOST_DB = 3,
    VGR_P_MAX_CUT_DB = 4,
    VGR_P_SPEED_DB_S = 5,      /* fader speed, dB per second                                 */
    VGR_P_WINDOW_MS = 6,       /* detector integration window (smoothness)                   */
    VGR_P_GATE_LUFS = 7,       /* noise floor / silence threshold                            */
    VGR_P_TOLERANCE_DB = 8,    /* dead-band around the target                                */
    VGR_P_SEPARATION = 9,      /* vocal isolation strictness 0..1                            */
    VGR_P_LOOKAHEAD_MS = 10,   /* detector look-ahead (adds latency)                         */
    VGR_P_LIMITER_ON = 11,
    VGR_P_LIMITER_CEIL_DB = 12,
    VGR_P_OUTPUT_GAIN_DB = 13,
    VGR_P_BYPASS = 14,
    VGR_P_MUTE = 15,
    VGR_P_TEST_TONE = 16,
    VGR_P_BUFFER_MS = 17,      /* capture->render jitter buffer (raise for Bluetooth)        */
    VGR_P_MUTE_ORIGINAL = 18,  /* app / system sources: silence the unprocessed original audio */
    VGR_PARAM_COUNT = 19
};

/* ---- Sources ------------------------------------------------------------------------------ */
enum vgr_source_type {
    VGR_SRC_RENDER_LOOPBACK = 0,   /* loopback of a playback device (device_id, "" = default)  */
    VGR_SRC_CAPTURE_DEVICE = 1,    /* recording device, e.g. "CABLE Output" or a microphone    */
    VGR_SRC_PROCESS = 2,           /* one application and its child processes (Win10 2004+)    */
    VGR_SRC_SYSTEM_EXCLUDE_SELF = 3 /* everything except VocalRider itself (Win10 2004+)       */
};

enum vgr_flow { VGR_FLOW_RENDER = 0, VGR_FLOW_CAPTURE = 1 };

enum vgr_state {
    VGR_STATE_STOPPED = 0,
    VGR_STATE_STARTING = 1,
    VGR_STATE_RUNNING = 2,
    VGR_STATE_WAITING_DEVICE = 3, /* device missing / invalidated: retrying automatically */
    VGR_STATE_ERROR = 4
};

typedef struct vgr_device_info {
    wchar_t id[VGR_STR_LEN];
    wchar_t name[VGR_STR_LEN];
    int32_t is_default;
    int32_t is_bluetooth;  /* best effort, from the device's enumerator / name */
} vgr_device_info;

typedef struct vgr_process_info {
    uint32_t pid;
    int32_t active;        /* session currently playing audio */
    wchar_t name[VGR_STR_LEN];
} vgr_process_info;

typedef struct vgr_status {
    int32_t state;
    int32_t using_fallback_output; /* selected output unavailable -> default device in use   */
    int32_t vocal_active;
    float in_peak_db;
    float in_lufs;
    float vocal_lufs;
    float backing_lufs;
    float out_peak_db;
    float out_lufs;
    float gain_db;
    float limiter_gr_db;
    float latency_ms;              /* estimated end-to-end latency added by VocalRider        */
    uint32_t capture_rate;
    uint32_t render_rate;
    uint32_t underruns;
    uint32_t overruns;
    uint32_t restarts;
    uint32_t device_list_version;  /* increments when Windows reports device changes         */
    wchar_t message[VGR_STR_LEN];
    wchar_t output_name[VGR_STR_LEN];
    int32_t muted_sessions;        /* apps whose original audio is currently silenced         */
} vgr_status;

typedef struct vgr_engine vgr_engine;

VGR_API int32_t VGR_CALL vgr_api_version(void);
VGR_API vgr_engine* VGR_CALL vgr_create(void);
VGR_API void VGR_CALL vgr_destroy(vgr_engine* e);

/* Device / app enumeration. Return the number of entries written (or <0 on error). */
VGR_API int32_t VGR_CALL vgr_enum_devices(vgr_engine* e, int32_t flow, vgr_device_info* out, int32_t max);
VGR_API int32_t VGR_CALL vgr_enum_processes(vgr_engine* e, vgr_process_info* out, int32_t max);

/* Configuration. Changing source/output while running restarts the streams in the background. */
VGR_API int32_t VGR_CALL vgr_set_source(vgr_engine* e, int32_t type, const wchar_t* device_id, uint32_t pid);
VGR_API int32_t VGR_CALL vgr_set_output(vgr_engine* e, const wchar_t* device_id);
VGR_API int32_t VGR_CALL vgr_start(vgr_engine* e);
VGR_API void VGR_CALL vgr_stop(vgr_engine* e);

VGR_API void VGR_CALL vgr_set_param(vgr_engine* e, int32_t id, float value);
VGR_API float VGR_CALL vgr_get_param(vgr_engine* e, int32_t id);
VGR_API void VGR_CALL vgr_get_status(vgr_engine* e, vgr_status* out);

/* Unmutes app sessions left muted by a VocalRider run that was killed or crashed. Safe to call
 * any time (e.g. from the uninstaller); returns 0 on success. */
VGR_API int32_t VGR_CALL vgr_restore_muted_sessions(void);

#ifdef __cplusplus
}
#endif

#endif /* VGR_API_H */
