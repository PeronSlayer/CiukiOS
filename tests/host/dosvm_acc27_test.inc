/* fx-acc27: a DOS extender reads CR0 in its real-mode startup (PMODE/W 1.33
 * pmodewe.asm "Save the real mode value of CR0") and, as a DPMI client, in
 * its protected-mode EXEC path. img26 acc-dos-extenders stopped the VM with
 * #GP at 1350:0544 (0F 20 C0) before PMWPROOF reached the DPMI host.
 * SPDX-License-Identifier: GPL-2.0-only */
static void test_acc27_cr0(void)
{
    for (unsigned pm = 0; pm < 2; pm++) {
        struct dosvm *v = fx27_vm(pm);
        const uint8_t code[] = {0x0F, 0x20, 0xC0, 0x0F, 0x22, 0xC0, 0x0F, 0x20, 0xD8};
        uint32_t base = fx27_linear(pm);
        CHECK(!dosvm_write(v, base, code, sizeof(code)));
        cur.tf.eip = fx27_code(pm); cur.tf.eax = 0x12345678u;
        CHECK(!(pm ? dpmi_io_repeat(v, &cur) : v86_emulate(&v->monitor, &cur)));
        CHECK(cur.tf.eax == V86_GUEST_CR0 && cur.tf.eip == fx27_code(pm) + 3);
        CHECK(!(pm ? dpmi_io_repeat(v, &cur) : v86_emulate(&v->monitor, &cur)));
        CHECK(cur.tf.eip == fx27_code(pm) + 6);
        /* CR3 is never exposed. */
        int rc = pm ? dpmi_io_repeat(v, &cur) : v86_emulate(&v->monitor, &cur);
        CHECK(pm ? cur.tf.eip != fx27_code(pm) + 9 : rc == -EFAULT);
        destroy(v, true); empty();
    }
    puts("PASS fx-acc27: CR0 reads give one stable value in V86 and DPMI PM; a same-value write retires, CR3 still faults");
}
