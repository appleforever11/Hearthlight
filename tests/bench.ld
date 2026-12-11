/*
 * Adds the test bench's code to libounce's switch.ld without moving anything
 * of the application's. Used by tests/Makefile.aarch64.
 *
 * The bench gets one section of its own, a page after the image: between the
 * application's last section and the argument buffer would have pushed that
 * buffer, and the slot that points to it, along by a page. The location counter
 * is put back where the application's link leaves it, so everything after
 * (.main.tls) is laid out as if the bench were not there.
 */
SECTIONS
{
	.hl.bench 0x4b0000 : { KEEP(*(.hl.bench)) } :data
	. = __tls_end;
} INSERT AFTER .main.tls;
