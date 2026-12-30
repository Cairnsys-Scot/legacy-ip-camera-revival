/* Entry points kept adjacent to the worker in the RAM-loaded FLAT image.
   The offline builder resolves the stock function references. */
.syntax unified
.arm
.section .text.start,"ax"
.macro service name
.global \name
.type \name,%function
\name:
    bx lr
.endm
service stock_start_thread
service stock_mixer
service stock_header
service stock_http
service stock_log
service stock_request_done

/* Both pinned handlers have already checked the user and viewer limit.
   On a private stream retain the ordinary access log, omitting only the
   ASF-specific header, video dimensions and stock stream counter. */
.global clip_route
clip_route:
    push {r4, lr}
    bl clip_header
    pop {r4, lr}
    cmp r0, #0
    bxeq lr
    bgt stock_log
    mov r0, #0
    ldmdb fp, {r4-r7, fp, sp, pc}

/* The sole HTTP dispatcher resets its query table and returns 2 after
   the log call. Transfer the socket only then. Rejoin its normal request
   cleanup, avoiding both ASF registration and immediate shutdown. */
.global clip_http
clip_http:
    push {r4, lr}
    mov r4, r0
    bl stock_http
    cmp r0, #2
    popne {r4, pc}
    mov r0, r4
    bl clip_transfer
    pop {r4, lr}
    cmp r0, #3
    beq stock_request_done
    bx lr
service stock_camera_read
#ifndef CNM_CLIP
service stock_camera_write
service stock_mic_wait
service stock_video_send
.word clip_play, clip_wait, clip_send

/* Storage Options Linux OABI. The first argument is always zero, so
   policy changes apply only to the calling microphone thread. */
.global clip_getpolicy
clip_getpolicy:
    mov r0, #0
    swi 0x90009d
    bx lr
.global clip_policy
clip_policy:
    mov r2, r1
    mov r1, r0
    mov r0, #0
    swi 0x90009c
    bx lr
#endif
service stock_grab
.word clip_video_read
.global clip_resolution
clip_resolution:
.word test_config
.word clip_grab, clip_multipart

/* Linux OABI sys_setpriority(PRIO_PROCESS, 0, nice). Only the audio reader. */
.global clip_priority
clip_priority:
    mov r2, r0
    mov r0, #0
    mov r1, #0
    swi 0x900061
    bx lr

/* The stock JPEG copy holds a mutex during a byte loop. On ARM7 only
   use aligned word transfers. The remainder uses the original byte order. */
.global clip_copy
clip_copy:
    mov ip, r0
    cmp r2, #32
    blo 2f
    tst r1, #3
    bne 2f
    ands r3, r0, #3
    bne 4f
    push {r4-r10, lr}
1:
    ldmia r1!, {r3-r10}
    stmia ip!, {r3-r10}
    sub r2, r2, #32
    cmp r2, #32
    bhs 1b
    pop {r4-r10, lr}
2:
    cmp r2, #0
    bxeq lr
3:
    ldrb r3, [r1], #1
    strb r3, [ip], #1
    subs r2, r2, #1
    bne 3b
    bx lr

/* The variable-length HTTP header often leaves the destination off a
   word boundary. Peel up to three bytes from the first aligned load.
   Repack subsequent groups with shifts (little endian). Never read a
   partial word or access unaligned words, even at either buffer edge. */
4:
    push {r4-r10, lr}
    lsl r4, r3, #3
    rsb r5, r4, #32
    ldr r6, [r1], #4
    sub r2, r2, #4
    mov r7, r6
5:
    strb r7, [ip], #1
    lsr r7, r7, #8
    add r3, r3, #1
    cmp r3, #4
    blo 5b
6:
    ldmia r1!, {r7-r10}
    lsr r3, r6, r5
    orr r3, r3, r7, lsl r4
    lsr r7, r7, r5
    orr r7, r7, r8, lsl r4
    lsr r8, r8, r5
    orr r8, r8, r9, lsl r4
    lsr r9, r9, r5
    orr r9, r9, r10, lsl r4
    stmia ip!, {r3,r7-r9}
    mov r6, r10
    sub r2, r2, #16
    cmp r2, #16
    bhs 6b
    lsr r6, r6, r5
7:
    strb r6, [ip], #1
    lsr r6, r6, #8
    subs r4, r4, #8
    bne 7b
    pop {r4-r10, lr}
    b 2b
service stock_camera_copy
service stock_video_message
service stock_snapshot
service stock_analyse
service stock_symbol
.word clip_symbol
.global clip_bits
clip_bits:
.word test_config
/* Populated by the offline linker from the model's four codebooks. */
.global clip_prefix
clip_prefix:
.space 2048
service stock_compare
service stock_reset_detector
service stock_ticks

/* Alarm thread at 0x14568 (Storage Options) or 0x14A74 (CNM).
   r0/r1 request a picture, fp-84 holds the motion flag. */
.global clip_sample
clip_sample:
    ldr r2, [fp, #-84]
#ifdef CNM_CLIP
    mov r3, r7
#else
    mov r3, r8
#endif
    b clip_observe
service stock_format
service stock_field
service stock_save

/* Keep the native view and motion flags intact. Register r8 holds the
   address of the video request flag at both caller sites. */
.global clip_demand
clip_demand:
    ldr r3, [r8]
    cmp r3, #0
    ldreq r3, =capture_enabled
    ldreq r3, [r3]
    bx lr
.ltorg
/* Keep callback roots when linking with --gc-sections. */
.word clip_mixer, clip_launch, clip_mic, clip_frame, clip_sample, clip_detect, clip_status, clip_save
.word clip_speed, clip_route, clip_http
.global clip_input_type
clip_input_type:
.word test_config
.global config_ref
config_ref:
.word test_config
.global clip_gates
clip_gates:
.word test_config
