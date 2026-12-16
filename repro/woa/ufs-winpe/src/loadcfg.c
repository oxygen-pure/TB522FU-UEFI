// Minimal IMAGE_LOAD_CONFIG_DIRECTORY64 (lld only emits one if _load_config_used exists). The kernel loader on this
// ARM64 build refuses images without it. SecurityCookie offset = 0x58, size 0x148 like inbox drivers.
typedef unsigned long long u64;
u64 __security_cookie = 0x00002B992DDFA232ULL;
const struct { unsigned int Size; unsigned int pad[21]; u64 *SecurityCookie; unsigned char rest[0x148 - 0x60]; }
  _load_config_used = { 0x148, { 0 }, &__security_cookie, { 0 } };
_Static_assert(sizeof(_load_config_used) == 0x148, "size");
_Static_assert(__builtin_offsetof(__typeof__(_load_config_used), SecurityCookie) == 0x58, "cookie offset");
