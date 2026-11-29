/* Small libc pieces the original build got from the SDK's KMC libc (modern-GCC build only). */
int abs(int x) { return x < 0 ? -x : x; }
