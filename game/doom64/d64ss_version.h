/* d64ss_version.h -- [MP] the romhack version, shown on the Options screen.
   Kept equal to tools/patcher/version.py by scripts/release.py (bump writes both, check compares them).
   [ports] a port's public build passes its own release version (-DD64SS_VERSION="x.y.z") from its builder's version
   file, so the Options screen shows the version of what the player installed. */
#ifndef D64SS_VERSION_H
#define D64SS_VERSION_H
#ifndef D64SS_VERSION
#define D64SS_VERSION "1.2.0"
#endif
#endif
