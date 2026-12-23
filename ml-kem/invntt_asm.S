    @ void invntt_asm(int16_t r[256]);
    
    .syntax unified
    .thumb
    .cpu cortex-m4

    .text
    .align  2
    .global invntt_asm
    .type invntt_asm, %function
    .thumb_func

    invntt_asm:

        push {r4-r11, lr}
        movw r11, #3329
        movt r11, #3327
        movw    r14, #20159             @ ((1<<26) + q/2) / q
        ldr r1, =zetas_asm
        adds r1, r1, #254
        movs r3, #4                  @ 2 coefficients = 4 bytes
        add r12, r0, #512

    .layer:
        mov r2, r0

    .group:
        ldrsh r5, [r1], #-2
        add r4, r2, r3          @ end = p + lenb

    .pair:
        ldr r6, [r2]      @ a0 = r[j+1]:r[j]
        ldr r7, [r2, r3]        @ a1 = r[j+len+1]:r[j+len]
        sadd16 r8, r6, r7
        ssub16 r7, r7, r6

        @ Barret reduction
        smulbb r9, r8, r14
        smultb r10, r8, r14
        add r9, r9, #0x2000000      @ round: + (1 << 25)
        add r10, r10, #0x2000000
        asrs r9, r9, #26
        asrs r10, r10, #26
        smulbb r9, r9, r11
        smulbb r10, r10, r11
        pkhbt r9, r9, r10, lsl #16
        usub16 r6, r8, r9

        @ Montgomery multiply (butterfly)
        smulbb  r8, r7, r5
        smultb  r9, r7, r5
        smulbt  r10, r8, r11
        smlabb  r8, r10, r11, r8
        smulbt r10, r9, r11
        smlabb r9, r10, r11, r9
        pkhtb r8, r9, r8, asr #16
        str r8, [r2, r3]            @ upper = diff * zeta
        str r6, [r2], #4            @ lower = reduced sum, p += 4

        cmp r2, r4
        bne .pair

        add r2, r2, r3              @ skip the upper half just written
        cmp r2, r12
        bne .group

        lsls r3, r3, #1              @ lenb <<= 1
        cmp r3, #256
        bls .layer

        movw r5, #1441
        mov r2, r0

    .scale:
        ldr     r6, [r2]
        smulbb  r8, r6, r5
        smultb  r9, r6, r5
        smulbt  r10, r8, r11
        smlabb  r8, r10, r11, r8
        smulbt  r10, r9, r11
        smlabb  r9, r10, r11, r9
        pkhtb   r8, r9, r8, asr #16
        str r8, [r2], #4

        cmp r2, r12
        bne .scale

        pop {r4-r11, pc}
        .size invntt_asm, .-invntt_asm



