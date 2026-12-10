// SessionMuter: takes the *original* sound of the captured applications off the speakers so only
// VocalRider's processed version is heard - with no virtual cable, driver or other software.
//
// How: Windows' per-application capture (process loopback) delivers an app's audio *after* its
// volume-mixer level is applied, and that level is an exact linear gain in the float mix engine
// (verified on a real audio stack by tools/wasapi_probe.cpp: 1.0 .. 1e-6 tracks within 0.01 dB).
// So each captured session is turned down to (its own level x kAttenuation) - inaudible - and the
// engine multiplies the captured signal by 1/kAttenuation, restoring it bit-for-bit in level.
//
// Mute state is never touched. Every change is recorded on disk; levels are restored on
// stop/exit and, after a crash or power loss, at the next start or by the uninstaller.
#pragma once

#include "ComUtil.h"

#include <string>
#include <vector>

namespace vgr::win {

class SessionMuter {
public:
    static constexpr float kAttenuation = 1e-5f; // -100 dB
    enum class Target { None, ProcessTree, EverythingExceptSelf };

    ~SessionMuter() { unwatch(); }

    // Selects which sessions to attenuate. Changing the target restores the previous ones first.
    void configure(IMMDeviceEnumerator* en, Target target, DWORD pid);

    // Attenuates matching sessions that are not yet attenuated (and re-asserts the level of ones
    // an app or the user turned back up). Returns true if any session was newly attenuated.
    bool update(IMMDeviceEnumerator* en);

    // Restores the original level of every session this instance attenuated.
    void restoreAll(IMMDeviceEnumerator* en);

    // Restores sessions recorded by a previous run that ended without restoring (crash, kill).
    static void recoverFromPreviousRun(IMMDeviceEnumerator* en);

    // Signals `wake` whenever any app creates a new audio session (so it is handled at once).
    void watch(IMMDeviceEnumerator* en, HANDLE wake);
    void unwatch();

    Target target() const { return target_; }
    int attenuatedCount() const { return static_cast<int>(entries_.size()); }

private:
    struct Entry {
        std::wstring instanceId; // unique per running session
        std::wstring sessionId;  // stable per application (crash recovery)
        float userLevel;         // the level to give back
        float setLevel;          // the level we set
    };

    bool matches(DWORD sessionPid, const std::vector<DWORD>& tree) const;
    void persist() const;

    Target target_ = Target::None;
    DWORD pid_ = 0;
    std::vector<Entry> entries_;
    std::vector<IAudioSessionManager2*> watched_; // managers carrying our new-session notification
    IAudioSessionNotification* notifier_ = nullptr;
};

} // namespace vgr::win
