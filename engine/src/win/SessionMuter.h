// SessionMuter: silences the *original* audio of the applications VocalRider is processing, so
// that only the processed signal is heard - no virtual audio cable or other software needed.
//
// Windows' process-loopback capture (used for the "All system audio" and "App:" sources) taps an
// application's audio before the volume mixer, so muting the app's audio session in the mixer
// removes it from the speakers while VocalRider keeps receiving it. (Verified on a real audio
// stack by tools/wasapi_probe.cpp in CI.)
//
// Every session we mute is recorded on disk; mutes are undone on stop/exit and, after a crash or
// power loss, at the next engine start, so no application is ever left silent.
#pragma once

#include "ComUtil.h"

#include <string>
#include <vector>

namespace vgr::win {

class SessionMuter {
public:
    enum class Target { None, ProcessTree, EverythingExceptSelf };

    // Selects what should be muted. Changing the target first restores the previous mutes.
    void configure(IMMDeviceEnumerator* en, Target target, DWORD pid);

    // Mutes matching sessions that are not muted yet (call periodically: new apps start playing).
    void update(IMMDeviceEnumerator* en);

    // Unmutes everything this instance muted.
    void restoreAll(IMMDeviceEnumerator* en);

    // Unmutes sessions recorded by a previous run that ended without restoring (crash, kill).
    static void recoverFromPreviousRun(IMMDeviceEnumerator* en);

    int mutedCount() const { return static_cast<int>(muted_.size()); }

private:
    struct Entry {
        std::wstring instanceId; // unique per running session
        std::wstring sessionId;  // stable per application (used for crash recovery)
    };

    bool matches(DWORD sessionPid, const std::vector<DWORD>& tree) const;
    void persist() const;

    Target target_ = Target::None;
    DWORD pid_ = 0;
    std::vector<Entry> muted_;
    std::vector<std::wstring> userMuted_; // sessions already muted by the user: never touched
};

} // namespace vgr::win
