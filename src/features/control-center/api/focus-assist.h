#pragma once
// Windows 10 Focus Assist ("Do not disturb") through the undocumented WNF state
// WNF_SHEL_QUIETHOURS_ACTIVE_PROFILE_CHANGED (0x0D83063EA3BF1C75).
// Values: 0 = off, 1 = priority only, 2 = alarms only.

namespace ada::sys {

bool focus_assist_supported();
int  focus_assist_mode();           // -1 on failure
bool set_focus_assist_mode(int mode);

} // namespace ada::sys
