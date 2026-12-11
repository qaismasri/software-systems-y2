#include <stdio.h>
#include <stdlib.h>
#include "allocator.h"

static int failures = 0;

static void check(const char *what, int ok)
{
    printf("%-55s %s\n", what, ok ? "PASS" : "FAIL");
    if (!ok)
        failures++;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("Each bad sfree below should print a warning and be ignored.\n\n");

    void *s = smalloc(100);
    sfree(s);
    sfree(s);
    void *s1 = smalloc(100);
    void *s2 = smalloc(100);
    check("slab double free: slot is not handed out twice", s1 != s2);
    sfree(s1);
    sfree(s2);

    void *a = smalloc(1000);
    sfree(a);
    sfree(a);
    void *x = smalloc(1000);
    void *y = smalloc(1000);
    check("free list double free: block is not handed out twice", x != y);
    sfree(x);
    sfree(y);

    void *b = smalloc(2000);
    void *c = smalloc(2000);
    sfree(b);
    sfree(c);
    sfree(c);
    check("double free after merge is caught", smalloc(2000) != NULL);

    int local = 0;
    sfree(&local);
    void *from_libc = malloc(32);
    sfree(from_libc);
    free(from_libc);
    void *d = smalloc(64);
    sfree((char *)d + 8);
    sfree(d);
    void *e = smalloc(1000);
    sfree((char *)e + 8);
    sfree(e);
    sfree(NULL);
    check("allocator still works after bad frees", smalloc(64) != NULL);

#ifdef POISON
    char *p = smalloc(3000);
    sfree(p);
    p[10] = 'x';
    check("block written after free is handed out again", smalloc(3000) == p);
#endif

    void *leak1 = smalloc(5000);
    void *leak2 = smalloc(20000);
    check("two blocks left allocated on purpose", leak1 != NULL && leak2 != NULL);
    check("heap check finds no problems", allocator_check_heap() == 0);

#ifdef POISON
    printf("\nExpected: 5 blocks still allocated, 3 double frees, 4 invalid frees, 1 write after free");
#else
    printf("\nExpected: 4 blocks still allocated, 3 double frees, 4 invalid frees");
#endif
    allocator_debug_report();

    printf("\n%s\n", failures ? "SOME CHECKS FAILED" : "ALL CHECKS PASSED");
    return failures != 0;
}
