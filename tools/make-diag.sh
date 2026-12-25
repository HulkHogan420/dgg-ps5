#!/usr/bin/env bash
# Writes build/tile/diag.c: a test that prints whether the PS5 connected each function the app uses.
cd "$(dirname "$(realpath "$0")")/.."
NAMES=$(nm -D --undefined-only build/tile/pie.elf | awk '{print $2}' | grep -vE '^(diag|__std(err|out|in)p$)')
{
echo '#include <stddef.h>'
echo 'void diagLine(const char*, const void*, const void*); int sceKernelDlsym(int, const char*, void**);'
for n in $NAMES; do echo "extern char i_$n[] __asm__(\"$n\");"; done
echo 'void diagImports(void) { void* p;'
for n in $NAMES; do echo "p = 0; sceKernelDlsym(0x2001, \"$n\", &p); if (!p) sceKernelDlsym(2, \"$n\", &p); diagLine(\"$n\", i_$n, p);"; done
echo '}'
} > build/tile/diag.c
