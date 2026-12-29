/* h264_mips.S: the innermost loops of h264sw.c by hand, for the Au1 core (one instruction per clock, a loaded value is there one clock later,
 * the instruction after a branch always runs). h264sw.c has the same in C for every other machine; both give identical pictures.
 *
 * Arithmetic decoder: R range (256 to 510), V value, B spare bits, P next byte. A context holds (state * 2 + likely value) * 8, which is
 * also the offset of its line in the table CT: 4 bytes range of the unlikely value, then the next context after a likely and an unlikely one. */
#define R $8
#define V $9
#define B $10
#define P $11
#define CT $12
/* struct CB */
#define cR 0
#define cV 4
#define cB 8
#define cP 12
#define cOUT 20
#define cCT 24
/* struct RC: what is the same for all blocks of a kind */
#define kSG 0
#define kLA 4
#define kAB 8
#define kTAB 12
#define kEND 16
#define kMAX2 20

        .text
        .set    noreorder
        .set    noat

/* state in s -> its line of the table in row, range of the unlikely value in l (before: R >> 6, which is 4 to 7). One instruction must follow before l is used */
.macro  LOOK s, row, l
        addu    \row, CT, \s
        addu    \l, \row, \l
        lbu     \l, -4(\l)
.endm
/* two more bytes */
.macro  REFILL t, u
        lbu     \t, 0(P)
        lbu     \u, 1(P)
        sll     V, V, 16
        sll     \t, \t, 8
        or      V, V, \t
        or      V, V, \u
        addiu   P, P, 2
.endm
/* the unlikely value came: s turns into the state with the other value in bit 3. B may be below 0 afterwards */
.macro  UNLIKELY s, row, l, sc, t, ctx, ofs
        subu    V, V, \sc
        clz     \t, \l
        addiu   \t, \t, -23
        sllv    R, \l, \t
        subu    B, B, \t
        lhu     \t, 6(\row)
        xori    \s, \s, 8
        sh      \t, \ofs(\ctx)
.endm
/* one whole decision: result in bit 3 of s */
.macro  DECIDE s, ctx, row, l, sc, t
        lhu     \s, 0(\ctx)
        srl     \l, R, 6
        LOOK    \s, \row, \l
        nop
        subu    R, R, \l
        sllv    \sc, R, B
        sltu    \t, V, \sc
        beqz    \t, 71f
         lhu    \t, 4(\row)
        sh      \t, 0(\ctx)
        andi    \t, R, 0x100
        bnez    \t, 79f
         nop
        addiu   B, B, -1
        bgez    B, 79f
         sll    R, R, 1
72:     REFILL  \t, \l
        b       79f
         addiu  B, B, 16
71:     UNLIKELY \s, \row, \l, \sc, \t, \ctx, 0
        bltz    B, 72b
         nop
79:
.endm

/* int h264_bin(CB *c, u16 *ctx): one decision, 0 or 1 */
        .section .text.h264_bin, "ax", @progbits
        .p2align 4
        .globl  h264_bin
        .type   h264_bin, @function
h264_bin:
        lw      CT, cCT($4)
        lw      R, cR($4)
        lhu     $2, 0($5)
        lw      B, cB($4)
        srl     $3, R, 6
        LOOK    $2, $6, $3
        lw      V, cV($4)
        subu    R, R, $3
        sllv    $7, R, B
        sltu    $14, V, $7
        beqz    $14, 1f
         lhu    $15, 4($6)
        andi    $14, R, 0x100
        srl     $2, $2, 3
        beqz    $14, 2f
         sh     $15, 0($5)
        sw      R, cR($4)
        jr      $31
         andi   $2, $2, 1
2:      addiu   B, B, -1                        /* range below 256: one shift */
        sll     R, R, 1
        bltz    B, 3f
         andi   $2, $2, 1
        sw      R, cR($4)
        jr      $31
         sw     B, cB($4)
3:      lw      P, cP($4)
        nop
        REFILL  $14, $15
        addiu   B, B, 16
        sw      R, cR($4)
        sw      V, cV($4)
        sw      P, cP($4)
        jr      $31
         sw     B, cB($4)
1:      UNLIKELY $2, $6, $3, $7, $14, $5, 0
        srl     $2, $2, 3
        bltz    B, 3b
         andi   $2, $2, 1
        sw      R, cR($4)
        sw      V, cV($4)
        jr      $31
         sw     B, cB($4)
        .size   h264_bin, . - h264_bin

/* int h264_resid(CB *c, const RC *k, u32 base, u16 *flag): one block of coefficients.
 * flag: context of its "coded" flag, 0 = it has none, the block is there. Adds to the list at c->out: place | value << 16.
 * Returns 0 = nothing, 1 = only the first coefficient, 2 = more. */
#define SP      96
#define CTX     $13                             /* context of the next "is there one here?" */
#define END     $14
#define POS     $15                             /* list of the places found, on the stack: number + 1 */
#define SG      $24
#define LA      $25                             /* distance to the context of "was it the last?" */
.macro  ENTER
        addiu   $sp, $sp, -SP
        sw      $16, 72($sp)
        sw      $17, 76($sp)
        lw      R, cR($4)
        lw      V, cV($4)
        lw      B, cB($4)
        lw      P, cP($4)
        lw      CT, cCT($4)
.endm
.macro  LEAVE
        lw      $16, 72($sp)
        lw      $17, 76($sp)
        sw      R, cR($4)
        sw      V, cV($4)
        sw      B, cB($4)
        sw      P, cP($4)
        jr      $31
         addiu  $sp, $sp, SP
.endm
        .section .text.h264_resid, "ax", @progbits
        .p2align 4
        .globl  h264_resid
        .type   h264_resid, @function
h264_resid:
        ENTER
        beqz    $7, 10f
         move   POS, $sp
        DECIDE  $2, $7, $1, $3, $16, $17
        andi    $2, $2, 8
        bnez    $2, 10f
         nop
        LEAVE
10:     lw      SG, kSG($5)
        lw      END, kEND($5)
        lw      LA, kLA($5)
        move    CTX, SG
        addu    END, SG, END
        lhu     $2, 0(CTX)
        srl     $3, R, 6

        /* which places have a coefficient? 17 clocks each when it goes well */
12:     LOOK    $2, $1, $3
        addiu   CTX, CTX, 2
        subu    R, R, $3
        sllv    $16, R, B
        sltu    $7, V, $16
        beqz    $7, 15f
         lhu    $7, 4($1)
        andi    $16, R, 0x100
        beqz    $16, 16f
         sh     $7, -2(CTX)
13:     andi    $7, $2, 8
14:     bnez    $7, 20f
         lhu    $2, 0(CTX)
        bne     CTX, END, 12b
         srl    $3, R, 6
        b       28f                             /* the last place needs no decision */
         subu   $3, CTX, SG
15:     UNLIKELY $2, $1, $3, $16, $7, CTX, -2
        bgez    B, 14b
         andi   $7, $2, 8
        b       17f
         nop
16:     addiu   B, B, -1
        sll     R, R, 1
        bgez    B, 14b
         andi   $7, $2, 8
17:     REFILL  $1, $3
        b       13b
         addiu  B, B, 16

20:     subu    $3, CTX, SG                     /* yes. Was it the last one? */
        srl     $3, $3, 1
        addu    $7, CTX, LA                     /* CTX is one ahead already */
        lhu     $2, -2($7)
        sb      $3, 0(POS)
        addiu   POS, POS, 1
        srl     $3, R, 6
        LOOK    $2, $1, $3
        nop
        subu    R, R, $3
        sllv    $16, R, B
        sltu    $17, V, $16
        beqz    $17, 25f
         lhu    $17, 4($1)
        sh      $17, -2($7)
        andi    $17, R, 0x100
        beqz    $17, 26f
23:      andi   $7, $2, 8
24:     bnez    $7, 30f
         lhu    $2, 0(CTX)
        bne     CTX, END, 12b
         srl    $3, R, 6
        b       28f
         subu   $3, CTX, SG
25:     UNLIKELY $2, $1, $3, $16, $17, $7, -2
        bgez    B, 24b
         andi   $7, $2, 8
        b       27f
         nop
26:     addiu   B, B, -1
        bgez    B, 24b
         sll    R, R, 1
27:     REFILL  $1, $3
        b       24b
         addiu  B, B, 16
28:     srl     $3, $3, 1
        addiu   $3, $3, 1
        sb      $3, 0(POS)
        addiu   POS, POS, 1

        /* how big are they? From the last to the first */
#undef CTX
#undef END
#undef SG
#undef LA
#define C1      $13                             /* context for "bigger than 1?" */
#define C2      $14                             /* context for "bigger still?" */
#define AB      $24
#define MAX2    $25
#define OUT     $7
#define TAB     $5
#define LIM     $19                             /* C1 stops here */
.macro  LEVELS  eight
30:     lbu     $2, 0($sp)
        subu    $3, POS, $sp
        sw      $18, 80($sp)
        sw      $19, 84($sp)
        lw      AB, kAB($5)
        lw      MAX2, kMAX2($5)
        lw      OUT, cOUT($4)
        lw      TAB, kTAB($5)
        addiu   C1, AB, 2
        addiu   C2, AB, 10
        addiu   LIM, AB, 8
        addu    MAX2, AB, MAX2
        addu    $3, $3, $2                      /* one coefficient at the first place: 1 + 1 */
        xori    $3, $3, 2
        sltu    $3, $0, $3
        addiu   $3, $3, 1
        sw      $3, 88($sp)                     /* what we return */

40:     lhu     $2, 0(C1)
        srl     $3, R, 6
        LOOK    $2, $1, $3
        lbu     $18, -1(POS)
        subu    R, R, $3
        sllv    $16, R, B
        sltu    $17, V, $16
        beqz    $17, 42f
         lhu    $17, 4($1)
        sh      $17, 0(C1)
        andi    $17, R, 0x100
        beqz    $17, 43f
         andi   $1, $2, 8
41:     bnez    $1, 50f
         addiu  POS, POS, -1
        beq     C1, LIM, 45f
         li     $2, 1
        addiu   C1, C1, 2
        /* sign, factor, store */
45:     addiu   B, B, -1
        bltz    B, 48f
         sll    $18, $18, 2
46:     addu    $18, TAB, $18
        lw      $3, -4($18)                     /* factor << 16 | place */
        sllv    $1, R, B
        sltu    $16, V, $1
        addiu   $16, $16, -1                    /* 0 = plus, -1 = minus */
        and     $1, $1, $16
        subu    V, V, $1
        xor     $2, $2, $16
        subu    $2, $2, $16
        srl     $1, $3, 16
        mul     $2, $2, $1
        andi    $3, $3, 0xffff
        addu    $3, $3, $6
        .if \eight
        addiu   $2, $2, 2
        sra     $2, $2, 2
        .endif
        sll     $2, $2, 16
        or      $2, $2, $3
        sw      $2, 0(OUT)
        bne     POS, $sp, 40b
         addiu  OUT, OUT, 4
        lw      $2, 88($sp)
        lw      $18, 80($sp)
        lw      $19, 84($sp)
        sw      OUT, cOUT($4)
        LEAVE
48:     REFILL  $1, $16
        b       46b
         addiu  B, B, 16
42:     UNLIKELY $2, $1, $3, $16, $17, C1, 0
        bgez    B, 41b
         andi   $1, $2, 8
        b       44f
         nop
43:     addiu   B, B, -1
        bgez    B, 41b
         sll    R, R, 1
44:     REFILL  $16, $17
        b       41b
         addiu  B, B, 16

        /* 2 or more: count on, up to 14 with contexts, then an exponential code */
50:     li      $18, 2
51:     DECIDE  $2, C2, $1, $3, $16, $17
        andi    $2, $2, 8
        beqz    $2, 58f
         li     $1, 15
        addiu   $18, $18, 1
        bne     $18, $1, 51b
         li     $3, 0
52:     addiu   B, B, -1                        /* how many ones? */
        bgez    B, 53f
         sllv   $1, R, B
        REFILL  $1, $16
        addiu   B, B, 16
        sllv    $1, R, B
53:     sltu    $16, V, $1
        bnez    $16, 54f
         slti   $16, $3, 20
        subu    V, V, $1
        bnez    $16, 52b
         addiu  $3, $3, 1
54:     li      $2, 1
55:     beqz    $3, 56f                         /* as many bits */
         addiu  $3, $3, -1
        addiu   B, B, -1
        bgez    B, 57f
         sllv   $1, R, B
        REFILL  $1, $16
        addiu   B, B, 16
        sllv    $1, R, B
57:     sltu    $16, V, $1
        bnez    $16, 55b
         sll    $2, $2, 1
        subu    V, V, $1
        b       55b
         addiu  $2, $2, 1
56:     addiu   $18, $2, 14
58:     move    $2, $18
        move    C1, AB                          /* from now on the first question has a context of its own */
        move    LIM, AB
        beq     C2, MAX2, 45b
         lbu    $18, 0(POS)
        b       45b
         addiu  C2, C2, 2
.endm
        LEVELS  0
        .size   h264_resid, . - h264_resid

/* int h264_resid8(CB *c, const RC *k, u32 base): an 8x8 block. Its contexts are looked up: k->end points to 63 offsets for "is there one here?",
 * and 64 further on to those for "was it the last?" */
#define NEXT    $13
#define END     $14
#define SG      $24
#define LA      $25
        .section .text.h264_resid8, "ax", @progbits
        .p2align 4
        .globl  h264_resid8
        .type   h264_resid8, @function
h264_resid8:
        ENTER
        lw      NEXT, kEND($5)
        lw      SG, kSG($5)
        lw      LA, kLA($5)
        move    POS, $sp
        lbu     $7, 0(NEXT)
        addiu   END, NEXT, 63
        sw      NEXT, 92($sp)
61:     addu    $7, SG, $7
        lhu     $2, 0($7)
        srl     $3, R, 6
        LOOK    $2, $1, $3
        addiu   NEXT, NEXT, 1
        subu    R, R, $3
        sllv    $16, R, B
        sltu    $17, V, $16
        beqz    $17, 64f
         lhu    $17, 4($1)
        sh      $17, 0($7)
        andi    $17, R, 0x100
        beqz    $17, 65f
         andi   $1, $2, 8
63:     bnez    $1, 67f
         lbu    $7, 0(NEXT)
        bne     NEXT, END, 61b
         lw     $3, 92($sp)
        b       28f
         subu   $3, NEXT, $3
64:     UNLIKELY $2, $1, $3, $16, $17, $7, 0
        bgez    B, 63b
         andi   $1, $2, 8
        b       66f
         nop
65:     addiu   B, B, -1
        bgez    B, 63b
         sll    R, R, 1
66:     REFILL  $16, $17
        b       63b
         addiu  B, B, 16
67:     lw      $3, 92($sp)                     /* yes. Was it the last one? */
        lbu     $7, 63(NEXT)
        subu    $3, NEXT, $3
        sb      $3, 0(POS)
        addu    $7, LA, $7
        lhu     $2, 0($7)
        srl     $3, R, 6
        LOOK    $2, $1, $3
        addiu   POS, POS, 1
        subu    R, R, $3
        sllv    $16, R, B
        sltu    $17, V, $16
        beqz    $17, 73f
         lhu    $17, 4($1)
        sh      $17, 0($7)
        andi    $17, R, 0x100
        beqz    $17, 74f
         andi   $1, $2, 8
68:     bnez    $1, 30f
         lbu    $7, 0(NEXT)
        bne     NEXT, END, 61b
         lw     $3, 92($sp)
        b       28f
         subu   $3, NEXT, $3
73:     UNLIKELY $2, $1, $3, $16, $17, $7, 0
        bgez    B, 68b
         andi   $1, $2, 8
        b       75f
         nop
74:     addiu   B, B, -1
        bgez    B, 68b
         sll    R, R, 1
75:     REFILL  $16, $17
        b       68b
         addiu  B, B, 16
28:     addiu   $3, $3, 1
        sb      $3, 0(POS)
        addiu   POS, POS, 1
        LEVELS  1
        .size   h264_resid8, . - h264_resid8
