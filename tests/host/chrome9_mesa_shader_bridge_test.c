/* SPDX-License-Identifier: MIT
 * Complete Mesa semantic IR -> matching UAPI -> complete kernel compiler.
 * This checks shader encoding, with no modeled ring, IRQ or GPU execution.
 */
#include "chrome9_fragment.h"
#include <stdio.h>
#include <string.h>

extern int chrome9_test_compile_fragment(const void *, unsigned, unsigned,
                                         unsigned result[18]);

int chrome9_mesa_shader_bridge_test(void)
{
    static const uint8_t swizzles[][4] = {
        {0, 1, 2, 3}, {3, 2, 1, 0}, {0, 0, 0, 0}, {3, 3, 3, 3},
    };
    unsigned tests = 0;
    for (unsigned constant = 0; constant < 32; ++constant) {
        for (unsigned swizzle = 0; swizzle < 4; ++swizzle) {
            for (unsigned negate = 0; negate < 2; ++negate) {
                struct chrome9_ps_ir ir = {.count = 1};
                struct chrome9_ps_program offline = {0};
                struct drm_chrome9_fragment_instruction instructions[
                    DRM_CHROME9_FRAGMENT_MAX_INSTRUCTIONS];
                unsigned count = 0;
                unsigned encoded[18] = {0};
                struct chrome9_ps_instruction *insn = &ir.instruction[0];
                insn->op = CHROME9_PS_OPCODE_MOV;
                insn->destination.file = CHROME9_PS_DESTINATION_COLOR;
                insn->destination.writemask = 0xf;
                insn->source[0].file = CHROME9_PS_SOURCE_CONSTANT;
                insn->source[0].id = constant;
                insn->source[0].modifier = negate ? CHROME9_PS_SOURCE_NEGATE : 0;
                memcpy(insn->source[0].swizzle, swizzles[swizzle], 4);
                bool offline_ok = chrome9_compile_ps_ir(&ir, &offline);
                bool native_ok = chrome9_fragment_build_instructions(&ir, 0, instructions, &count);
                int kernel_result = native_ok ? chrome9_test_compile_fragment(
                    instructions, count, constant + 1, encoded) : -1;
                /* The kernel maps logical c16..31 to native rows 32..47
                 * (chrome9_fragment_native_constant). The offline template
                 * encoder carries raw native row IDs. Check that relocation
                 * separately, then compare every remaining control/ALU bit.
                 * MOV reads source A, whose row is bits 13:8 of word 2.
                 */
                uint32_t expected_alu[4];
                memcpy(expected_alu, offline.alu[0], sizeof(expected_alu));
                unsigned native_row = constant < 16 ? constant : constant + 16;
                expected_alu[2] = (expected_alu[2] & ~(0x3fu << 8)) | (native_row << 8);
                if (!offline_ok || !native_ok || kernel_result ||
                    encoded[0] != offline.alu_count || encoded[1] != offline.tau_count ||
                    memcmp(encoded + 2, offline.control, sizeof(offline.control)) ||
                    memcmp(encoded + 14, expected_alu, sizeof(expected_alu))) {
                    printf("shader bridge mismatch c%u swizzle%u negate%u\n",
                           constant, swizzle, negate);
                    printf("offline=%d native=%d kernel=%d\n", offline_ok, native_ok, kernel_result);
                    for (unsigned word = 0; word < 12; ++word)
                        if (encoded[2 + word] != offline.control[word])
                            printf("control%u kernel=%08x offline=%08x\n", word,
                                   encoded[2 + word], offline.control[word]);
                    for (unsigned word = 0; word < 4; ++word)
                        if (encoded[14 + word] != expected_alu[word])
                            printf("alu%u kernel=%08x expected=%08x\n", word,
                                   encoded[14 + word], expected_alu[word]);
                    return 1;
                }
                ++tests;
            }
        }
    }
    printf("Mesa IR/UAPI/kernel encoding and constant-bank relocation: %u shaders PASS\n", tests);
    return 0;
}
