/* y2r_mips.S - the loop of y2r.c by hand: void y2r_mips(const struct y2r_job *). Same steps, same result; the compiler ran out
 * of registers there. Two pixels at a time, 16 bits each; a pair with a colour outside 0..255 goes through the clip tables.
 * One instruction between a load and its use where possible (the Au1 waits otherwise). */
        .set    noreorder
        .set    noat
#define Y0   $8
#define Y1   $9
#define U    $10
#define V    $11
#define O    $12
#define Q    $13
#define END  $14
#define OVER $15
#define M5   $24
#define M6   $25
#define MB   $5
#define MFF  $6
#define TAB  $7
#define R    $16
#define G    $17
#define B    $18
#define A    $19
#define C    $20
#define T    $21
#define LEFT $22
#define X    $23
/* struct y2r_tab: cv 0, cu 2048, r5 4096, g6 5632, b5 7168; entry 256 of the clip tables = value 0 */
#define oCU  2048
#define oR5  (4096 + 512)
#define oG6  (5632 + 512)
#define oB5  (7168 + 512)

        /* y (two pixels as they lie in memory) -> $2, slow: label of its clipped twin, back: where that returns to */
        .macro  PAIR y, slow, back
        or      \y, \y, $3
        and     \y, \y, MFF
        addu    $2, \y, R
        addu    $3, \y, G
        addu    T, \y, B
        or      $1, $2, $3
        or      $1, $1, T
        and     $1, $1, OVER
        bnez    $1, \slow
         and    $2, $2, M5
        sll     $2, $2, 8
        and     $3, $3, M6
        sll     $3, $3, 3
        srl     T, T, 3
        and     T, T, MB
        or      $2, $2, $3
        or      $2, $2, T
\back:
        .endm

        .macro  LOOK c, tab, hi, lo             /* both pixels of one colour */
        sll     $1, \c, 16
        sra     $1, $1, 15
        addu    $1, $1, TAB
        addu    \hi, $1, $3
        lhu     \hi, \tab(\hi)
        addu    \lo, $1, T
        lhu     \lo, \tab(\lo)
        sll     \hi, \hi, 16
        .endm

        .macro  CLIP y, slow, back
\slow:  srl     $3, \y, 15
        andi    T, \y, 0xff
        sll     T, T, 1
        LOOK    R, oR5, $2, X
        or      $2, $2, X
        LOOK    G, oG6, \y, X
        or      $2, $2, \y
        or      $2, $2, X
        LOOK    B, oB5, \y, X
        or      $2, $2, \y
        b       \back
         or     $2, $2, X
        .endm

        .section .text.y2r_mips,"ax",@progbits
        .align  5
        .globl  y2r_mips
        .type   y2r_mips,@function
        .ent    y2r_mips
y2r_mips:
        addiu   $29, $29, -32
        sw      $16, 0($29)
        sw      $17, 4($29)
        sw      $18, 8($29)
        sw      $19, 12($29)
        sw      $20, 16($29)
        sw      $21, 20($29)
        sw      $22, 24($29)
        sw      $23, 28($29)
        lw      Y0, 0($4)
        lw      U, 4($4)
        lw      V, 8($4)
        lw      O, 12($4)
        lw      $2, 16($4)                      /* line lengths: y, chroma, picture */
        lw      $3, 24($4)
        lw      TAB, 28($4)
        addu    Y1, Y0, $2
        addu    Q, O, $3
        lui     OVER, 0xff00
        ori     OVER, OVER, 0xff00
        lui     M5, 0x00f8
        ori     M5, M5, 0x00f8
        lui     M6, 0x00fc
        ori     M6, M6, 0x00fc
        lui     MB, 0x001f
        ori     MB, MB, 0x001f
        lui     MFF, 0x00ff
        ori     MFF, MFF, 0x00ff
        li      LEFT, 8
        .align  4
1:      addiu   END, O, 32
2:      lbu     $2, 0(U)
        lbu     $3, 0(V)
        lhu     A, 0(Y0)
        lhu     C, 0(Y1)
        sll     $2, $2, 3
        sll     $3, $3, 3
        addu    $2, $2, TAB
        addu    $3, $3, TAB
        lw      B, oCU($2)
        lw      $1, oCU+4($2)
        lw      G, 4($3)
        lw      R, 0($3)
        addiu   Y0, Y0, 2
        addu    G, G, $1
        sll     $3, A, 8
        PAIR    A, .Lslow1, .Lback1
        sll     $3, C, 8
        sw      $2, 0(O)
        PAIR    C, .Lslow2, .Lback2
        addiu   O, O, 4
        sw      $2, 0(Q)
        addiu   U, U, 1
        addiu   V, V, 1
        addiu   Y1, Y1, 2
        bne     O, END, 2b
         addiu  Q, Q, 4

        lw      $2, 16($4)
        lw      $3, 20($4)
        lw      $1, 24($4)
        addiu   LEFT, LEFT, -1
        sll     $2, $2, 1
        addiu   Y0, Y0, -16
        addiu   Y1, Y1, -16
        addu    Y0, Y0, $2
        addu    Y1, Y1, $2
        addiu   $3, $3, -8
        addu    U, U, $3
        addu    V, V, $3
        sll     $1, $1, 1
        addiu   $1, $1, -32
        addu    O, O, $1
        bnez    LEFT, 1b
         addu   Q, Q, $1

        lw      $16, 0($29)
        lw      $17, 4($29)
        lw      $18, 8($29)
        lw      $19, 12($29)
        lw      $20, 16($29)
        lw      $21, 20($29)
        lw      $22, 24($29)
        lw      $23, 28($29)
        jr      $31
         addiu  $29, $29, 32

        CLIP    A, .Lslow1, .Lback1
        CLIP    C, .Lslow2, .Lback2
        .end    y2r_mips
        .size   y2r_mips, . - y2r_mips
