/* Standalone ARM Linux OABI entry. No libc, startup relocations or flash. */
.syntax unified
.arm
.section .text.start,"ax"
.global _start
_start:
    bic sp, sp, #7
#ifdef SMOKE
    mov r0, #1
    adr r1, message
    mov r2, #(finish-message)
    swi 0x900004
    mov r0, #0
#else
    bl ram_test
#endif
    swi 0x900001
    b .
#ifdef SMOKE
message:
    .ascii "CS FLAT OK\n"
finish:
#else
/* Linux OABI calls used by the RAM test and the on-device transport. */
.macro syscall name,number
.global \name
.type \name,%function
\name:
    swi (0x900000 + \number)
    bx lr
.endm
syscall cs_read,3
syscall _exit,1
syscall cs_write,4
#if defined(CAMERA_SYSTEM) || defined(SEED_TEST)
syscall cs_open,5
#endif
syscall cs_close,6
#ifdef MIC_VIEWER
syscall cs_unlink,10
syscall cs_rename,38
#endif
#ifdef MIC_BOOT
syscall cs_setitimer,104
#endif
#ifdef CNM_CLIP
syscall cs_pipe,42
#endif
syscall cs_ioctl,54
syscall cs_fcntl,55
syscall cs_gettimeofday,78
syscall cs_socketcall,102
syscall cs_poll,168
#endif
