    .syntax unified
    .thumb
    .cpu cortex-m4

    .text
    .align  2
    .type zetas_asm, %object
    .size zetas_asm, 256
    .global zetas_asm
    .type zetas_asm, %object

    zetas_asm:
        .hword  -1044,  -758,  -359, -1517,  1493,  1422,   287,   202
        .hword   -171,   622,  1577,   182,   962, -1202, -1474,  1468
        .hword    573, -1325,   264,   383,  -829,  1458, -1602,  -130
        .hword   -681,  1017,   732,   608, -1542,   411,  -205, -1571
        .hword   1223,   652,  -552,  1015, -1293,  1491,  -282, -1544
        .hword    516,    -8,  -320,  -666, -1618, -1162,   126,  1469
        .hword   -853,   -90,  -271,   830,   107, -1421,  -247,  -951
        .hword   -398,   961, -1508,  -725,   448, -1065,   677, -1275
        .hword  -1103,   430,   555,   843, -1251,   871,  1550,   105
        .hword    422,   587,   177,  -235,  -291,  -460,  1574,  1653
        .hword   -246,   778,  1159,  -147,  -777,  1483,  -602,  1119
        .hword  -1590,   644,  -872,   349,   418,   329,  -156,   -75
        .hword    817,  1097,   603,   610,  1322, -1285, -1465,   384
        .hword  -1215,  -136,  1218, -1335,  -874,   220, -1187, -1659
        .hword  -1185, -1530, -1278,   794, -1510,  -854,  -870,   478
        .hword   -108,  -308,   996,   991,   958, -1460,  1522,  1628

    .global ntt_asm
    .type ntt_asm, %function
    ntt_asm:
    @ zetas[128]: signed int16, Montgomery form
    @ r1 = zp   r2 = p   r3 = lenb   r4 = end   r5 = zeta
    @ r6 = a0   r7 = a1  r8 = t0     r9 = t1    r10 = m
    @ r11 = qr  r12 = r+512

        push {r4-r11, lr}
        movw r11, #3329          @ r11: qr = (3327 << 16) | 3329
        movt r11, #3327
        ldr r1, =zetas_asm
        adds r1, r1, #2           @ zp = &zetas[1]
        mov r3, #256
        add r12, r0, #512
    
    layer:
        mov     r2, r0                  @ p = r

    group:
        ldrsh   r5, [r1], #2
        add     r4, r2, r3              @ end = p + lenb

    pair:
        ldr     r6, [r2]                @ a0 = r[j+1]:r[j]
        ldr     r7, [r2, r3]            @ a1 = r[j+len+1]:r[j+len]

        @ Montgomery multiply (butterfly)
        smulbb  r8, r7, r5
        smultb  r9, r7, r5
        smulbt  r10, r8, r11
        smlabb  r8, r10, r11, r8
        smulbt r10, r9, r11
        smlabb r9, r10, r11, r9
        pkhtb r8, r9, r8, asr #16
        usub16 r7, r6, r8
        uadd16 r6, r6, r8
        str r7, [r2, r3]
        str r6, [r2], #4

        cmp     r2, r4
        bne     pair                    @ until p == end

        add     r2, r2, r3              @ skip the upper half just written
        cmp     r2, r12
        bne     group                   @ until p == r + 512

        lsrs    r3, r3, #1              @ lenb >>= 1
        cmp     r3, #4
        bhs     layer                   @ lenb = 256..4: 7 layers

        pop {r4-r11, pc}
        
    .size ntt_asm, .-ntt_asm

