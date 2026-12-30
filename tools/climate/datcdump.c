/* datcdump - PC side of the climate tests: blocks on stdin -> one packed message per line, as hex. Uses the unit's code. */
#include <stdio.h>
#include "../../app/cplink/cpdatc.h"
int main(void)
{
    unsigned char b[DATC_BLOCK], m[DATC_MSG]; datc_t d; int i;
    while (fread(b, 1, sizeof(b), stdin) == sizeof(b)) {
        datc_decode(b, &d); datc_pack(&d, m);
        for (i = 0; i < DATC_MSG; i++) printf("%02x", m[i]);
        printf("\n");
    }
    return 0;
}
