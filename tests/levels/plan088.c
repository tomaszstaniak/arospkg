/* What arospkg 0.8 answers to "install ID" with a given catalogue file:
 * its own planner (src/libpkg/relations.c of the released source this is
 * compiled with), as ops.c calls it before anything is downloaded.
 *   plan088 INDEX.json ID [INSTALLED-VERSION]   for x86_64, ABIv1 */
#include "relations.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    static rel_plan p;
    static rel_inst have;
    static char json[1 << 20];
    FILE *f = argc > 2 ? fopen(argv[1], "rb") : NULL;
    size_t n = f ? fread(json, 1, sizeof json - 1, f) : 0;
    if (!n) return 3;
    if (argc > 3) {
        snprintf(have.id, sizeof have.id, "%s", argv[2]);
        snprintf(have.version, sizeof have.version, "%s", argv[3]);
        snprintf(have.arch, sizeof have.arch, "x86_64");
        snprintf(have.abi, sizeof have.abi, "v1");
        have.rel_known = 1;
    }
    rel_plan_install(json, n, &have, argc > 3, argv[2], "x86_64", "v1", argc > 3, &p);
    if (p.ok) printf("installs %s %s\n", p.ops[p.nops - 1].id, p.ops[p.nops - 1].version);
    else printf("refuses: %s\n", p.why);
    return !p.ok;
}
