# ROM entry point: clear .bss, set the boot stack, jump to I_Start.
# Adapted from doom64ultra (GPL-3) src/entry.s.
.set noat
.set noreorder

.section .start, "ax"
.global __start
__start:
    la      $t0, _bss_start
    la      $t1, _bss_size
1:
    addi    $t1, $t1, -8
    sw      $zero, 0($t0)
    sw      $zero, 4($t0)
    bnez    $t1, 1b
    addi    $t0, $t0, 8
    la      $t2, I_Start
    la      $sp, bootStack + 0x2000   # STACKSIZE from i_main.h
    jr      $t2
    nop
