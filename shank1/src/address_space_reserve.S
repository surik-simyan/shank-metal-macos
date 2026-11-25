/*
 * Reserve [0x00001000 .. 0x80000000) inside __LEGACY before dyld, Rosetta, or
 * libmalloc can claim low 32-bit pages.  Size = 0x80000000 - 0x1000 = 0x7FFFF000.
 */
.globl _lp32_legacy_reservation
.zerofill __LEGACY,__reserve,_lp32_legacy_reservation,2147479552,12
