// newlib-nano system call stubs. The Vault has no file system and no stdout
// (RTT output goes through knd::rtt directly); these exist only so the C
// library links without "not implemented" warnings. All fail cleanly.
#include <cerrno>
#include <sys/stat.h>

extern "C" {
int _close(int) { errno = EBADF; return -1; }
int _lseek(int, int, int) { errno = ESPIPE; return -1; }
int _read(int, char*, int) { errno = EBADF; return -1; }
int _write(int, const char*, int) { errno = EBADF; return -1; }
int _fstat(int, struct stat* st) { st->st_mode = S_IFCHR; return 0; }
int _isatty(int) { return 1; }
int _getpid() { return 1; }
int _kill(int, int) { errno = EINVAL; return -1; }
void _exit(int) { for (;;) {} }
}
