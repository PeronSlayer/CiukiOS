/* SPDX-License-Identifier: MIT
 * fx-sis315 round 9: the GL lighting scenes, written once and run twice: by the vendor-ICD harness
 * (sisload_lit.inc; captures pinned by tests/host/test_sis315_vendor.py test_lighting) and by the
 * CiukiOS renderer inside Mesa 6.5.3 (tests/host/sis315_mesa_test.c). Each scene is one context.
 * Scene zlit: one lit triangle per mark after a GL lighting state change, so each mark shows the
 * registers the chip's transform-and-lighting engine receives for that state (every GL value is
 * distinct, so a register word names the GL parameter it came from); zlit2: the arithmetic of those
 * words (cutoff cosine, eye-space position and spot direction under model-views, the colour
 * conversions at their boundaries, two-sided lighting with clockwise front faces, GL_RESCALE_NORMAL,
 * the lit layouts with textures and colour material, the words an unlit draw keeps after lighting);
 * zlitv: per-point materials between glBegin and glEnd (the vendor sends each point as its own
 * draw, as in zvc/v_lit). docs/design/sis315-3d-commands.md Section 5.1.
 *
 * The includer provides the GL entry points by their GL names, mark(const char *), LIT_TABLE (the
 * first parameter of every function here, named tbl), LIT_MTC(unit, s, t) (glMultiTexCoord2fARB)
 * LIT_ACT(unit) (glActiveTextureARB) and LIT_EXPECT_ERROR(error) (the GL error the previous call
 * raises; the Mesa test checks it, the vendor harness cannot read it). GL constants are written as numbers because the harness
 * has no GL headers. CiukiOS-written; it contains no vendor code or data.
 *
 * lit_expect: the digest of what sisgl.dll sends in each mark, per class (0x400, 0x800), computed by
 * lit_digest in test_sis315_vendor.py from the captures and by the Mesa test from CiukiOS's
 * streams: FNV-1a (32-bit) over, for every 3D vertex packet of the mark in order, the register
 * words in force (register, value; ascending) of 0x8AAC, 0x8AB0, 0x8AB4, 0x8ADC, 0x8AE0, 0x8B00
 * (without bit 9), 0x8B04, 0x9400, 0x9610-0x9630, 0x9A00 (without the fog bits 19:17), 0x9A04,
 * 0x9A10-0x9A50, 0x9AA4-0x9AAC, then 0x9A60-0x9AA0 when two-sided (0x9400 & 9 == 9), then, when lit
 * (0x8ADC = 1), every word of each slot enabled in 0x9A00 [7:0] (class 0x400: 32 words from 0x9B00 +
 * 0x80 * slot, class 0x800: 24 words from 0x9B00 + 0x60 * slot), a register never written in the
 * context being left out, and then the packet's length and words. Words are fed as four
 * little-endian bytes. Left out: the fog words 0x9A54-0x9A5C, the fog bits of 0x9A00 and 0x8B00
 * bit 9, which sisgl.dll leaves as earlier draws set them (fog parameters of other modes, the fog
 * mode after glDisable(GL_FOG), bit 9 after texturing) also without lighting [C:fog2/f_off,
 * multitex/mt_unit1_only, zbm/bm_qc]; CiukiOS does not copy that (report item R9-4). */
#define LIT_DEVIATES 1u /* the vendor's words differ from CiukiOS's by a recorded decision */
struct lit_expect { const char *scene, *mark; uint32_t digest[2]; unsigned flags; };
static const struct lit_expect lit_expect[] = {
    {"zlit", "l_none", {0x580dc9edu, 0x52e400bau}, 0},
    {"zlit", "l_dir0_default", {0x8de22b61u, 0x4361d30au}, 0},
    {"zlit", "l_dir0", {0xd4f7eb77u, 0x0e6bc33cu}, 0},
    {"zlit", "l_pos0", {0x1a59cc36u, 0xe4d3dff8u}, 0},
    {"zlit", "l_att", {0xee7e3064u, 0x5cdd0512u}, 0},
    {"zlit", "l_spot", {0x067f8ebdu, 0x041cedc3u}, 0},
    {"zlit", "l_spot_dir", {0xcfc8cc6du, 0xb86d413au}, 0},
    {"zlit", "l_only0", {0xcfc8cc6du, 0xb86d413au}, 0},
    {"zlit", "l_only1", {0xb6baa255u, 0x37c617e7u}, 0},
    {"zlit", "l_only2", {0x3ebae0eeu, 0xc7164b08u}, 0},
    {"zlit", "l_only3", {0xb674fc4au, 0x3d3cb220u}, 0},
    {"zlit", "l_only4", {0xbef4ae86u, 0x9eeab8a7u}, 0},
    {"zlit", "l_only5", {0xd6a79555u, 0x9df04c27u}, 0},
    {"zlit", "l_only6", {0x449d7b2cu, 0x3da6dfafu}, 0},
    {"zlit", "l_only7", {0x3c2cbb0cu, 0x7e073666u}, 0},
    {"zlit", "l_all8", {0x1f3afc8fu, 0x692a3cdbu}, 0},
    {"zlit", "l_mat", {0x26a187a2u, 0x34321bc1u}, 0},
    {"zlit", "l_shin0", {0xc919a07du, 0xdfcbd486u}, 0},
    {"zlit", "l_shin1", {0x09e25af8u, 0x1728b03fu}, 0},
    {"zlit", "l_shin2", {0xbed69478u, 0x110bc5bfu}, 0},
    {"zlit", "l_shin3", {0xbd81bf1du, 0x6c2bffe6u}, 0},
    {"zlit", "l_shin4", {0xb3bb6c1fu, 0x33ad1758u}, 0},
    {"zlit", "l_shin5", {0xacee8174u, 0x9f914003u}, 0},
    {"zlit", "l_scene_amb", {0xc085b34bu, 0x6fd4bd74u}, 0},
    {"zlit", "l_local", {0xdb787e1bu, 0xe4ae1dc4u}, 0},
    {"zlit", "l_two", {0x3cd4a51du, 0x5b7bcbb6u}, 0},
    {"zlit", "l_sep", {0x84a54a0du, 0x41dd8472u}, 0},
    {"zlit", "l_cm_ad", {0x1cdc7370u, 0x45f029aau}, 0},
    {"zlit", "l_cm_d", {0x1cdc7370u, 0x45f029aau}, 0},
    {"zlit", "l_cm_a", {0x1cdc7370u, 0x45f029aau}, 0},
    {"zlit", "l_cm_s", {0x4d98b2deu, 0x8708109cu}, 0},
    {"zlit", "l_cm_e", {0x0b839dedu, 0x75bff767u}, 0},
    {"zlit", "l_cm_front", {0x0b839dedu, 0x75bff767u}, 0},
    {"zlit", "l_mv", {0xfd80d001u, 0x22239127u}, 0},
    {"zlit", "l_scale", {0x5775cbbdu, 0x92a0ff0fu}, 0},
    {"zlit", "l_normalize", {0x4c013d1du, 0x5a6c776fu}, 0},
    {"zlit", "l_rescale", {0x92ca0c14u, 0x8c49fa7au}, 0},
    {"zlit", "l_flat", {0x54e70459u, 0x53f4ebe6u}, LIT_DEVIATES},
    {"zlit", "l_lines", {0x990fe317u, 0x0c1521a4u}, 0},
    {"zlit", "l_points", {0x56b01334u, 0x1e4ac693u}, 0},
    {"zlit", "l_fog", {0xe694faf1u, 0x10f49dfeu}, 0},
    {"zlit", "l_tex", {0xf780a525u, 0xd4336002u}, 0},
    {"zlit", "l_off", {0x909bcbacu, 0xa347256bu}, 0},
    {"zlit2", "m_cut0", {0xefa109b2u, 0x57ce7274u}, 0},
    {"zlit2", "m_cut1", {0xeacd72feu, 0xc665cbccu}, 0},
    {"zlit2", "m_cut2", {0xff7dc767u, 0x55a8ee9du}, 0},
    {"zlit2", "m_cut3", {0x9c32358eu, 0x9889cab8u}, 0},
    {"zlit2", "m_cut4", {0xd4150d4du, 0x72753073u}, 0},
    {"zlit2", "m_cut5", {0xcb3fee65u, 0x6a579cc3u}, 0},
    {"zlit2", "m_cut6", {0x66cc4423u, 0x5d2c4c81u}, 0},
    {"zlit2", "m_cut7", {0x3b4cf910u, 0x84f9df8au}, 0},
    {"zlit2", "m_cut8", {0x28907032u, 0x48e972f4u}, 0},
    {"zlit2", "m_cut9", {0xb2f1ce68u, 0xa2e66ae6u}, 0},
    {"zlit2", "m_cut10", {0x3da00639u, 0x9eff7a9fu}, 0},
    {"zlit2", "m_cut11", {0xfd402b76u, 0x13383374u}, 0},
    {"zlit2", "m_cut12", {0x57235f83u, 0xdd1e8f01u}, 0},
    {"zlit2", "m_cut13", {0x3e51970au, 0xa2f82a08u}, 0},
    {"zlit2", "m_cut14", {0xc2d45739u, 0x38d36fffu}, 0},
    {"zlit2", "m_cut15", {0x89de20c1u, 0x78973b13u}, 0},
    {"zlit2", "m_cut16", {0xd8709986u, 0x2636d21cu}, 0},
    {"zlit2", "m_cut17", {0x27ef2305u, 0x8b618777u}, 0},
    {"zlit2", "m_cut18", {0xab1b5dcdu, 0x2b38d90bu}, 0},
    {"zlit2", "m_cut19", {0x812702adu, 0x4cab1cefu}, 0},
    {"zlit2", "m_dir_cut90", {0xcfc8cc6du, 0xb86d413au}, 0},
    {"zlit2", "m_dir_cut905", {0xcfc8cc6du, 0xb86d413au}, 0},
    {"zlit2", "m_mv0_0", {0x976195e5u, 0x5a7c6b6bu}, 0},
    {"zlit2", "m_mv0_1", {0x87a6103bu, 0x004db3a5u}, 0},
    {"zlit2", "m_mv0_2", {0x23f110fdu, 0xef20f973u}, 0},
    {"zlit2", "m_mv0_3", {0x5cf18199u, 0xf4d91d13u}, 0},
    {"zlit2", "m_mv0_4", {0x3915a1e3u, 0x414b94e1u}, 0},
    {"zlit2", "m_mv1_0", {0x0e029d0du, 0x03583153u}, 0},
    {"zlit2", "m_mv1_1", {0x5fab1a05u, 0x2a5062d7u}, 0},
    {"zlit2", "m_mv1_2", {0x3c978d4bu, 0x6dd83f63u}, 0},
    {"zlit2", "m_mv1_3", {0xd4e0f60eu, 0x8964373bu}, 0},
    {"zlit2", "m_mv1_4", {0xf0d52205u, 0x768051cbu}, 0},
    {"zlit2", "m_mv2_0", {0x07318a56u, 0xa436da94u}, LIT_DEVIATES},
    {"zlit2", "m_mv2_1", {0xc76caa75u, 0xade565f7u}, LIT_DEVIATES},
    {"zlit2", "m_mv2_2", {0x01ad63fau, 0xf905d64cu}, LIT_DEVIATES},
    {"zlit2", "m_mv2_3", {0x1aefec66u, 0x5a85b8e0u}, LIT_DEVIATES},
    {"zlit2", "m_mv2_4", {0x78178365u, 0x247538dfu}, LIT_DEVIATES},
    {"zlit2", "m_mv3_0", {0xeef18e9bu, 0xf9428a95u}, 0},
    {"zlit2", "m_mv3_1", {0x0052e102u, 0xa229a0b4u}, 0},
    {"zlit2", "m_mv3_2", {0xd58509f7u, 0xc02218a3u}, 0},
    {"zlit2", "m_mv3_3", {0x159262f6u, 0xadb2f263u}, 0},
    {"zlit2", "m_mv3_4", {0xe8e22f9au, 0xc32ffbf4u}, 0},
    {"zlit2", "m_col0", {0x70ddc4f3u, 0x6224eeb0u}, 0},
    {"zlit2", "m_col1", {0x7af22cc5u, 0xa812b1b6u}, 0},
    {"zlit2", "m_col2", {0x4abb47fbu, 0x3c79772cu}, 0},
    {"zlit2", "m_col3", {0x5a1d503cu, 0x3763e8b7u}, 0},
    {"zlit2", "m_col4", {0x7d1b6288u, 0x08971a33u}, 0},
    {"zlit2", "m_col5", {0xe80aa2f3u, 0x757a1d6cu}, 0},
    {"zlit2", "m_col6", {0xe3a71cc6u, 0x9362a369u}, 0},
    {"zlit2", "m_col7", {0x3ebfbcfbu, 0xed147a7cu}, 0},
    {"zlit2", "m_col8", {0x0ce384e7u, 0x5851a27cu}, 0},
    {"zlit2", "m_col9", {0x1d5c83bau, 0x9f650591u}, 0},
    {"zlit2", "m_col10", {0x75d707a2u, 0x3481469du}, 0},
    {"zlit2", "m_col11", {0xa8c8ae23u, 0x74c1fe1cu}, 0},
    {"zlit2", "m_col12", {0x249bdb38u, 0xed8cc823u}, 0},
    {"zlit2", "m_col13", {0xc7963a1fu, 0x403cc518u}, 0},
    {"zlit2", "m_col14", {0xb1953284u, 0x7c8262afu}, 0},
    {"zlit2", "m_col15", {0x30ed6290u, 0x9cbdc0fbu}, 0},
    {"zlit2", "m_col16", {0xbf6dbf4au, 0xceef7c81u}, 0},
    {"zlit2", "m_col17", {0x03cd7603u, 0xb2333facu}, 0},
    {"zlit2", "m_col18", {0x559833f9u, 0xdbd90412u}, 0},
    {"zlit2", "m_col19", {0xc9f05094u, 0x04cdcfefu}, 0},
    {"zlit2", "m_col20", {0x6286989fu, 0x4b5532f4u}, 0},
    {"zlit2", "m_col21", {0xde48ae03u, 0xab34fbe8u}, 0},
    {"zlit2", "m_col22", {0x47bda409u, 0xce7b7812u}, 0},
    {"zlit2", "m_col23", {0x3d317c84u, 0x64984e23u}, 0},
    {"zlit2", "m_col24", {0xf2d09ce3u, 0xf9b6e814u}, 0},
    {"zlit2", "m_col25", {0x30d4c869u, 0x3d8657beu}, 0},
    {"zlit2", "m_col26", {0x829a348fu, 0x1f359aa8u}, 0},
    {"zlit2", "m_col27", {0x66706766u, 0x5612d9adu}, 0},
    {"zlit2", "m_col28", {0x1bbc0a49u, 0x74f8f9dau}, 0},
    {"zlit2", "m_col29", {0x20ffedb2u, 0x289351b9u}, 0},
    {"zlit2", "m_col30", {0x295ce90du, 0x86f0c6cau}, 0},
    {"zlit2", "m_col31", {0x94e94e26u, 0xa43cdf3du}, 0},
    {"zlit2", "m_col32", {0xd85bd428u, 0x67cd824bu}, 0},
    {"zlit2", "m_col33", {0x5a37195eu, 0xda72be7du}, 0},
    {"zlit2", "m_col34", {0x77134b98u, 0x48936c8bu}, 0},
    {"zlit2", "m_col35", {0xe3abeaacu, 0x6797f38bu}, 0},
    {"zlit2", "m_col36", {0x26cf9407u, 0x94174ac8u}, 0},
    {"zlit2", "m_col37", {0xa889c924u, 0x198b9b63u}, 0},
    {"zlit2", "m_col38", {0x6394ff5bu, 0x7797d158u}, 0},
    {"zlit2", "m_col39", {0xcd6b52a1u, 0x4c68f346u}, 0},
    {"zlit2", "m_col40", {0xe0ae4ac5u, 0x3e8cca8eu}, 0},
    {"zlit2", "m_col41", {0x4a005e08u, 0x566f0503u}, 0},
    {"zlit2", "m_col42", {0xa6e5f237u, 0x0422cb48u}, 0},
    {"zlit2", "m_col43", {0x74d84ba4u, 0x70605857u}, 0},
    {"zlit2", "m_col44", {0xc3dcb583u, 0x96043df8u}, 0},
    {"zlit2", "m_col45", {0x02bcc844u, 0xae74465bu}, 0},
    {"zlit2", "m_col46", {0x59ca3dbfu, 0x3ec56324u}, 0},
    {"zlit2", "m_col47", {0xb51972a7u, 0xedced5e4u}, 0},
    {"zlit2", "m_col48", {0x24cd930bu, 0x04af3468u}, 0},
    {"zlit2", "m_col49", {0x57ef2d66u, 0x481d693du}, 0},
    {"zlit2", "m_col50", {0xb7e03cc1u, 0xb1fd1f42u}, 0},
    {"zlit2", "m_col51", {0xa9b0e91eu, 0xcdb9f7a5u}, 0},
    {"zlit2", "m_col52", {0x9c1e5826u, 0xbe213a9du}, 0},
    {"zlit2", "m_col53", {0x2ca50759u, 0x25c93886u}, 0},
    {"zlit2", "m_col54", {0x3edd342au, 0xa0eb17f1u}, 0},
    {"zlit2", "m_col55", {0x11640148u, 0x77d0ae63u}, 0},
    {"zlit2", "m_col56", {0x4152e4acu, 0x09b0a723u}, 0},
    {"zlit2", "m_col57", {0x839d1c9cu, 0x652b8a17u}, 0},
    {"zlit2", "m_col58", {0xb3220cb7u, 0xacb7552cu}, 0},
    {"zlit2", "m_col59", {0xfb4650d5u, 0x79ee218au}, 0},
    {"zlit2", "m_col60", {0x28fd0e35u, 0xe7fc754au}, 0},
    {"zlit2", "m_col61", {0xb0167dfdu, 0xcf4a77b6u}, 0},
    {"zlit2", "m_col62", {0x111b9f66u, 0x4282cd69u}, 0},
    {"zlit2", "m_col63", {0xb80de97au, 0x8be07c61u}, 0},
    {"zlit2", "m_two_cw", {0xbfe14e4bu, 0x1f1d0441u}, 0},
    {"zlit2", "m_rescale_id", {0x57855b4du, 0x423c6da7u}, 0},
    {"zlit2", "m_rescale_s2", {0xde2de488u, 0xa2cee96au}, 0},
    {"zlit2", "m_norescale_s2", {0x98e83208u, 0x34c5a2eau}, 0},
    {"zlit2", "m_cm_tex", {0xdad5e70au, 0x180a59d4u}, 0},
    {"zlit2", "m_tex2", {0xcf15e5ccu, 0x15675624u}, 0},
    {"zlit2", "m_cm_tex2", {0x149c7448u, 0xe7f33520u}, 0},
    {"zlit2", "m_lit_before_off", {0x97618aecu, 0x0df3b382u}, 0},
    {"zlit2", "m_off_after", {0x91369f02u, 0x58ad6735u}, 0},
    {"zlit2", "m_cm_d_fresh", {0x59e7b277u, 0x0aaa7ea9u}, 0},
    {"zlit2", "m_off_after_cm", {0x12ab8405u, 0x97547946u}, 0},
    {"zlitv", "v_lit", {0xb5832be3u, 0xbdcb8913u}, 0},
    {"zlitv", "v_lit_pos", {0xcdf750cfu, 0x303e8aebu}, 0},
    {"zlitcm", "cm_base0", {0xf879c56du, 0x16e24e43u}, 0},
    {"zlitcm", "cm_probe0", {0x0b48f035u, 0x8495e8fbu}, 0},
    {"zlitcm", "cm_base1", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm", "cm_probe1", {0xee95a058u, 0x186d6b92u}, 0},
    {"zlitcm", "cm_base2", {0x0d84ad10u, 0x38319deau}, 0},
    {"zlitcm", "cm_probe2", {0xff1f34a7u, 0xe555a059u}, 0},
    {"zlitcm", "cm_base3", {0xd1719620u, 0xe80048bau}, 0},
    {"zlitcm", "cm_probe3", {0x388cb6afu, 0x47344e91u}, 0},
    {"zlitcm", "cm_base4", {0xd1719620u, 0xe80048bau}, 0},
    {"zlitcm", "cm_probe4", {0x85215207u, 0xebff9a41u}, 0},
    {"zlitcm", "cm_base5", {0xd1d0cbb8u, 0xe740b02au}, 0},
    {"zlitcm", "cm_probe5", {0xef36a2e6u, 0x590de7ccu}, 0},
    {"zlitcm", "cm_base6", {0xd1d0cbb8u, 0xe740b02au}, 0},
    {"zlitcm", "cm_probe6", {0xef36a2e6u, 0x590de7ccu}, 0},
    {"zlitcm", "cm_base7", {0xd1d0cbb8u, 0xe740b02au}, 0},
    {"zlitcm", "cm_probe7", {0xb868aaaeu, 0x1b8b8638u}, 0},
    {"zlitcm", "cm_base8", {0xd9c4e5ecu, 0xcf9a316au}, 0},
    {"zlitcm", "cm_probe8", {0x34644787u, 0xcb2b8f35u}, 0},
    {"zlitcm", "cm_base9", {0xd9c4e5ecu, 0xcf9a316au}, 0},
    {"zlitcm", "cm_probe9", {0xae92604du, 0x33b77697u}, 0},
    {"zlitcm", "cm_base10", {0xd9c4e5ecu, 0xcf9a316au}, 0},
    {"zlitcm", "cm_probe10", {0x2626eb5du, 0x83e52f4bu}, 0},
    {"zlitcm", "cm_base11", {0xd9c4e5ecu, 0xcf9a316au}, 0},
    {"zlitcm", "cm_probe11", {0x57b5245eu, 0x0fcca708u}, 0},
    {"zlitcm", "cm_base12", {0xd9c4e5ecu, 0xcf9a316au}, 0},
    {"zlitcm", "cm_probe12", {0xcb255aacu, 0x9b7d73eeu}, 0},
    {"zlitcm", "cm_base13", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe13", {0x429e2e5bu, 0xfc4ca02du}, 0},
    {"zlitcm", "cm_base14", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe14", {0xd3a8cbb6u, 0x4fc28110u}, 0},
    {"zlitcm", "cm_base15", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe15", {0xdfd3ff6cu, 0x6a702cc2u}, 0},
    {"zlitcm", "cm_base16", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe16", {0x7bdb5d7cu, 0x1ac4e832u}, 0},
    {"zlitcm", "cm_base17", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe17", {0xc555d5d3u, 0xdb577871u}, 0},
    {"zlitcm", "cm_base18", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe18", {0x92b02322u, 0x4477fe14u}, 0},
    {"zlitcm", "cm_base19", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe19", {0x2d591a47u, 0x80d822b5u}, 0},
    {"zlitcm", "cm_base20", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe20", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_base21", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe21", {0xbbeb1642u, 0xb3bee394u}, LIT_DEVIATES},
    {"zlitcm", "cm_base22", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe22", {0xbbeb1642u, 0x7850f874u}, 0},
    {"zlitcm", "cm_base23", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe23", {0xbbeb1642u, 0x7850f874u}, 0},
    {"zlitcm", "cm_base24", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe24", {0xf3a40318u, 0xbba7f60eu}, 0},
    {"zlitcm", "cm_base25", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe25", {0x255b9348u, 0x6c86806eu}, 0},
    {"zlitcm", "cm_base26", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe26", {0x56693a06u, 0x963c9ca0u}, 0},
    {"zlitcm", "cm_base27", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe27", {0xd3462bc8u, 0x1fe400feu}, 0},
    {"zlitcm", "cm_base28", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe28", {0xbbeb1642u, 0x7850f874u}, 0},
    {"zlitcm", "cm_base29", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe29", {0x072ba6b0u, 0xaf73ca2eu}, 0},
    {"zlitcm", "cm_base30", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe30", {0x9e480a82u, 0x65b08934u}, 0},
    {"zlitcm", "cm_base31", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe31", {0xbbeb1642u, 0x7850f874u}, 0},
    {"zlitcm", "cm_base32", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe32", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_base33", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe33", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_base34", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe34", {0xbbeb1642u, 0x7850f874u}, 0},
    {"zlitcm", "cm_base35", {0x43349d80u, 0x5f1e3066u}, 0},
    {"zlitcm", "cm_probe35", {0xbbeb1642u, 0x7850f874u}, 0},
    {"zlitva", "a_nocolour", {0x7a3c0e95u, 0xb1c5b3dbu}, 0},
    {"zlitva", "a_colour", {0xae996d75u, 0x19ae49bbu}, 0},
    {"zlitva", "a_after", {0x7a3c0e95u, 0xb1c5b3dbu}, 0},
    {"zlitva", "a_two", {0xbbec998du, 0x80f4ba3fu}, 0},
    {"zlitva", "a_elements", {0x196471f5u, 0x3bc52fe7u}, 0},
    {"zlitva", "a_multi", {0xbbec998du, 0x80f4ba3fu}, 0},
    {"zlitva", "a_strip", {0x2e8c5b5eu, 0x17f1ef98u}, 0},
    {"zlitva", "a_locked", {0xbbec998du, 0x80f4ba3fu}, 0},
    {"zlitva", "a_element", {0x03cdfecdu, 0x1806b473u}, 0},
    {"zlitva", "a_mixed", {0x2a4bb1c3u, 0xfd3e971du}, 0},
    {"zlitva", "l_outside", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zlitva", "l_inside", {0xae996d75u, 0x19ae49bbu}, 0},
    {"zlitva", "l_after", {0x0abe8335u, 0x710d9afbu}, 0},
    {"zlitva", "l_two", {0xce71f98du, 0xf8c794ffu}, 0},
    {"zlitva", "l_between", {0xb4c0026du, 0xa72229cfu}, 0},
    {"zlitva", "l_first_current", {0xc9340f15u, 0xef381bdbu}, 0},
    {"zlitva", "l_array", {0xa36c154du, 0xd10c4d8fu}, 0},
    {"zlitva", "l_compile_execute", {0x58b9336bu, 0x83d819bdu}, LIT_DEVIATES},
    {"zlitva", "l_replay", {0x58b9336bu, 0x83d819bdu}, LIT_DEVIATES},
    {"zlitva", "i_two", {0x80cfac47u, 0x8f36331du}, 0},
    {"zlitva", "i_two_in", {0x86bd6487u, 0xbe0ab9bdu}, 0},
    {"zlitva", "i_next", {0x0abe8335u, 0x710d9afbu}, 0},
    {"zlitva", "i_flush", {0x429e1525u, 0xebf74485u}, 0},
    {"zlitva", "i_nov", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zlitva", "a_then_i", {0x5e7b97e7u, 0xc276ab9du}, 0},
    {"zlitva", "r_inside", {0x868408c7u, 0xddbb6269u}, 0},
    {"zlitva", "r_again", {0x868408c7u, 0xddbb6269u}, 0},
    {"zlitva", "r_c1", {0xf4ccd187u, 0x8d9bfaf9u}, 0},
    {"zlitva", "r_plain", {0x69aa7cb5u, 0xf4afb96bu}, 0},
    {"zlitva", "ce_plain", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zlitva", "ce_after", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zlitva", "r_outside", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zlitva", "r_outside_after", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zlitva", "v_im", {0xae996d75u, 0x19ae49bbu}, 0},
    {"zlitva", "v_im_after", {0x2781c505u, 0x974e5ecbu}, 0},
    {"zlitva", "v_ar", {0xae996d75u, 0x19ae49bbu}, 0},
    {"zlitva", "v_ar_after", {0x7a3c0e95u, 0xb1c5b3dbu}, 0},
    {"zlitva", "v_li", {0x868408c7u, 0xddbb6269u}, 0},
    {"zlitva", "v_li_after", {0x97d0a7a5u, 0xeed3dcbbu}, 0},
    {"zlitva", "v_lo0", {0x7a3c0e95u, 0xb1c5b3dbu}, 0},
    {"zlitva", "v_lo", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zlitva", "l_materials", {0x7f792bc1u, 0x7eb7377bu}, LIT_DEVIATES},
    {"zlitva", "i_materials", {0x3712cfccu, 0xb56c4eb4u}, 0},
    {"zlitcm2", "c2_base0", {0xf879c56du, 0x16e24e43u}, 0},
    {"zlitcm2", "c2_probe0", {0x0b48f035u, 0x8495e8fbu}, 0},
    {"zlitcm2", "c2_base1", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe1", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base2", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe2", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base3", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe3", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base4", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe4", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base5", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe5", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base6", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe6", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base7", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe7", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base8", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe8", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base9", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe9", {0x416e186fu, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base10", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe10", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base11", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe11", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base12", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe12", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base13", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe13", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base14", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe14", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base15", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe15", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base16", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe16", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base17", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe17", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base18", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe18", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base19", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe19", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base20", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe20", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base21", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe21", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base22", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe22", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base23", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe23", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base24", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe24", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base25", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe25", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base26", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe26", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base27", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe27", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base28", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe28", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base29", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe29", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base30", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe30", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base31", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe31", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base32", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe32", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base33", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe33", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base34", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe34", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base35", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe35", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base36", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe36", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base37", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe37", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base38", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe38", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base39", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe39", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base40", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe40", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base41", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe41", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base42", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe42", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base43", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe43", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base44", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe44", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base45", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe45", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base46", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe46", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base47", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe47", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base48", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe48", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base49", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe49", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base50", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe50", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base51", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe51", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base52", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe52", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base53", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe53", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base54", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe54", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base55", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe55", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base56", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe56", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base57", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe57", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base58", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe58", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base59", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe59", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base60", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe60", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base61", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe61", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base62", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe62", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base63", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe63", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base64", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe64", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base65", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe65", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base66", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe66", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base67", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe67", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base68", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe68", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base69", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe69", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base70", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe70", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base71", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe71", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base72", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe72", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base73", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe73", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base74", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe74", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base75", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe75", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base76", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe76", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base77", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe77", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base78", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe78", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base79", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe79", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base80", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe80", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base81", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe81", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base82", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe82", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base83", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe83", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base84", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe84", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base85", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe85", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base86", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe86", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base87", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe87", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base88", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe88", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base89", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe89", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base90", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe90", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base91", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe91", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base92", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe92", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base93", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe93", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base94", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe94", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base95", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe95", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base96", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe96", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base97", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe97", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base98", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe98", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base99", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe99", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base100", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe100", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base101", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe101", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base102", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe102", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base103", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe103", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base104", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe104", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base105", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe105", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base106", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe106", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base107", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe107", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base108", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe108", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base109", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe109", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base110", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe110", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base111", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe111", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base112", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe112", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base113", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe113", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base114", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe114", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base115", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe115", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base116", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe116", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base117", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe117", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base118", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe118", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base119", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe119", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base120", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe120", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base121", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe121", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base122", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe122", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base123", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe123", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base124", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe124", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base125", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe125", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base126", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe126", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base127", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe127", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base128", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe128", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base129", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe129", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base130", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe130", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base131", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe131", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base132", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe132", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base133", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe133", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base134", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe134", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base135", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe135", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base136", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe136", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base137", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe137", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base138", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe138", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base139", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe139", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base140", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe140", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base141", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe141", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base142", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe142", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base143", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe143", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base144", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe144", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base145", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe145", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base146", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe146", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base147", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe147", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base148", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe148", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base149", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe149", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base150", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe150", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base151", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe151", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base152", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe152", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base153", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe153", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base154", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe154", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base155", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe155", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base156", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe156", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base157", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe157", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base158", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe158", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base159", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe159", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base160", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe160", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base161", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe161", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base162", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe162", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base163", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe163", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base164", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe164", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base165", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe165", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base166", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe166", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base167", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe167", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base168", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe168", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base169", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe169", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base170", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe170", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base171", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe171", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base172", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe172", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base173", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe173", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base174", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe174", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base175", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe175", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base176", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe176", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base177", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe177", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base178", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe178", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base179", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe179", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base180", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe180", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base181", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe181", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base182", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe182", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base183", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe183", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base184", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe184", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base185", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe185", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base186", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe186", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base187", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe187", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base188", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe188", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base189", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe189", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base190", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe190", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base191", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe191", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base192", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe192", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base193", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe193", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base194", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe194", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base195", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe195", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_base196", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe196", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_base197", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_probe197", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_sbase0", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same0", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase1", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same1", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase2", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same2", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase3", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same3", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase4", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same4", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase5", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same5", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase6", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same6", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase7", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same7", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase8", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same8", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase9", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same9", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase10", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same10", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_sbase11", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same11", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase12", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same12", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase13", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same13", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase14", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same14", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase15", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same15", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase16", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same16", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_sbase17", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same17", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase18", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same18", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase19", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same19", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase20", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same20", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_sbase21", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same21", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase22", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same22", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase23", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same23", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase24", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same24", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase25", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same25", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase26", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same26", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase27", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same27", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase28", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same28", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase29", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same29", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase30", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same30", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase31", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same31", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase32", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same32", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase33", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same33", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase34", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same34", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase35", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same35", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase36", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same36", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase37", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same37", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase38", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same38", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase39", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same39", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase40", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same40", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase41", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same41", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase42", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same42", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase43", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same43", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase44", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same44", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_sbase45", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same45", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase46", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same46", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_sbase47", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same47", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase48", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same48", {0x416e186fu, 0x6c725bb9u}, 0},
    {"zlitcm2", "c2_sbase49", {0x796b6ac5u, 0xa3c7498bu}, 0},
    {"zlitcm2", "c2_same49", {0x416e186fu, 0x6c725bb9u}, 0},
    /* round 11: packet boundaries (pkt_calls.inc) */
    {"zpkt", "l_s0", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s1", {0x7f3f42bdu, 0x759d82f9u}, 0},
    {"zpkt", "l_s2", {0x7f3f42bdu, 0x759d82f9u}, 0},
    {"zpkt", "l_s3", {0xf31713bcu, 0x02df0b1au}, 0},
    {"zpkt", "l_s4", {0xc22233f3u, 0x363a3779u}, 0},
    {"zpkt", "l_s5", {0x0ff0f2b4u, 0xc868379au}, 0},
    {"zpkt", "l_s6", {0xf8ef0263u, 0x73fd3281u}, 0},
    {"zpkt", "l_s7", {0x48b692c3u, 0x5100c7f1u}, 0},
    {"zpkt", "l_s8", {0x7d7de4b4u, 0x67747892u}, 0},
    {"zpkt", "l_s9", {0x7d7de4b4u, 0x67747892u}, 0},
    {"zpkt", "l_s10", {0xd2c5aa41u, 0x6ea3785du}, 0},
    {"zpkt", "l_s11", {0x79caf270u, 0x78cd425au}, 0},
    {"zpkt", "l_s12", {0x5452b676u, 0x193b8080u}, 0},
    {"zpkt", "l_s13", {0x8cce80e2u, 0x1766ac8cu}, 0},
    {"zpkt", "l_s14", {0x8cce80e2u, 0x1766ac8cu}, 0},
    {"zpkt", "l_s15", {0x3b9e9f92u, 0x2752fd8cu}, 0},
    {"zpkt", "l_s16", {0x8cce80e2u, 0x1766ac8cu}, 0},
    {"zpkt", "l_s17", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s18", {0x8cce80e2u, 0x1766ac8cu}, 0},
    {"zpkt", "l_s19", {0x7f3f42bdu, 0x759d82f9u}, 0},
    {"zpkt", "l_s20", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s21", {0x1b07de34u, 0x5bb141e2u}, 0},
    {"zpkt", "l_s22", {0x5d8b86c2u, 0xc95dc42cu}, 0},
    {"zpkt", "l_s23", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s24", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s25", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s26", {0x6eec8415u, 0xdf4a0befu}, 0},
    {"zpkt", "l_s27", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s28", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s29", {0xac25c402u, 0x9cf7e1acu}, 0},
    {"zpkt", "l_s30", {0x248215a7u, 0x7f0ba14bu}, 0},
    {"zpkt", "l_c1", {0x0b54e742u, 0xcaa1301eu}, 0},
    {"zpkt", "l_c2", {0x346552f7u, 0xb62dadefu}, 0},
    {"zpkt", "l_c3", {0x6acb1a49u, 0x55fc2839u}, 0},
    {"zpkt", "l_c4", {0x3b7ec74fu, 0xa9641303u}, 0},
    {"zpkt", "l_c5", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c6", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c7", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c8", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c9", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c10", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c11", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c12", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c13", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c14", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c15", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c16", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c17", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c18", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c19", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c20", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_c21", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c22", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c24", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_c25", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_c26", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_c27", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_c28", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c29", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c30", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c31", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_c32", {0x9f6ebf37u, 0xc49c593fu}, 0},
    {"zpkt", "l_c33", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_c34", {0xaf85f4ffu, 0x3f4422d6u}, 0},
    {"zpkt", "l_p0", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p1", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p2", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p3", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p4", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p5", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p6", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p7", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p8", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p9", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p10", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p11", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p12", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p13", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p14", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p15", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p16", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p17", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p18", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p19", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p20", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p21", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p22", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p23", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p24", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p25", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p26", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p27", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p28", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p29", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p30", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p31", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p32", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p33", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p34", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p35", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p36", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p37", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p38", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p39", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p40", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p41", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p42", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p43", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p44", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p45", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p46", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p47", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p48", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p49", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p50", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p51", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p52", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p53", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p54", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p55", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p56", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p57", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p58", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p59", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p60", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p61", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p62", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p63", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p64", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p65", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p66", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p67", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p68", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p69", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p70", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p71", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p72", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p73", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p74", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p75", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p76", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p77", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p78", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p79", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p80", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p81", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p82", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p83", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p84", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p85", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p86", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p87", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p88", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p89", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p90", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p91", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p92", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p93", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p94", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p95", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p96", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p97", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p98", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p99", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p100", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p101", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p102", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p103", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p104", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p105", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p106", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p107", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p108", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p109", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p110", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p111", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p112", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p113", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p114", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p115", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p116", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p117", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p118", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p119", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p120", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p121", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p122", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p123", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p124", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p125", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p126", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p127", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p128", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p129", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p130", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p131", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p132", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p133", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p134", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p135", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p136", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p137", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p138", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p139", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p140", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p141", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p142", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p143", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p144", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p145", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p146", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p147", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p148", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p149", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p150", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p151", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p152", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p153", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p154", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p155", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p156", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p157", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p158", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p159", {0xd0b5c9afu, 0x0ecad567u}, 0},
    {"zpkt", "l_p160", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p161", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p162", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p163", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p164", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p165", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p166", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p167", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p168", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p169", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p170", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p171", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p172", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p173", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p174", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p175", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p176", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p177", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p178", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p179", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p180", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p181", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p182", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p183", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p184", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p185", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p186", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p187", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p188", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p189", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p190", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p191", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p192", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p193", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p194", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_p195", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p196", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_p197", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_q0", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q1", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q2", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q3", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q4", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q5", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q6", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q7", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q8", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q9", {0xb993ca19u, 0x0ecad567u}, 0},
    {"zpkt", "l_q10", {0xb993ca19u, 0x1b2ba48fu}, 0},
    {"zpkt", "l_q11", {0x969dc3e4u, 0x29c16cc0u}, 0},
    {"zpkt", "l_q12", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q13", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q14", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q15", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q16", {0x5f90ba46u, 0x85a8b574u}, 0},
    {"zpkt", "l_q17", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q18", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q19", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q20", {0x5f90ba46u, 0x85a8b574u}, 0},
    {"zpkt", "l_q21", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q22", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q23", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q24", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q25", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q26", {0x7e5332f3u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q27", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q28", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q29", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q30", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q31", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q32", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q33", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q34", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q35", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q36", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q37", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q38", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q39", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q40", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q41", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q42", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q43", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q44", {0x5f90ba46u, 0x85a8b574u}, 0},
    {"zpkt", "l_q45", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q46", {0x5f90ba46u, 0x85a8b574u}, 0},
    {"zpkt", "l_q47", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q48", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_q49", {0x5f90ba46u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_r0", {0x5f90ba46u, 0x85a8b574u}, 0},
    {"zpkt", "l_r1", {0x5f90ba46u, 0x85a8b574u}, 0},
    {"zpkt", "l_r2", {0x7e5332f3u, 0x9aafd9bfu}, 0},
    {"zpkt", "l_r3", {0x8f674b24u, 0xe25a0994u}, 0},
    {"zpkt", "l_r4", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_r5", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r6", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r7", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r8", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r9", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r10", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r11", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r12", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r13", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r14", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_r15", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r16", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_r17", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_r18", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_r19", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_r20", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r21", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r22", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r23", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r24", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r25", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r26", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r27", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r28", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r29", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r30", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r31", {0xeab1a8d1u, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r32", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_r33", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpkt", "l_r34", {0xeab1a8d1u, 0xf30fe947u}, 0},
    {"zpkt", "l_r35", {0xdd66dacfu, 0x9f7a9f9bu}, 0},
    {"zpku", "u_s0", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s1", {0x524bd153u, 0x701225a3u}, 0},
    {"zpku", "u_s2", {0x524bd153u, 0x701225a3u}, 0},
    {"zpku", "u_s3", {0xd6931e7cu, 0x186318a7u}, 0},
    {"zpku", "u_s4", {0x0794c8dfu, 0xebb90204u}, 0},
    {"zpku", "u_s5", {0x8c31f20au, 0xee1c0895u}, 0},
    {"zpku", "u_s6", {0xec44811du, 0xaf44e522u}, 0},
    {"zpku", "u_s7", {0xbac3197du, 0xe81a12c2u}, 0},
    {"zpku", "u_s8", {0x031d2b04u, 0x988ccfdfu}, 0},
    {"zpku", "u_s9", {0x031d2b04u, 0x988ccfdfu}, 0},
    {"zpku", "u_s10", {0x54c77427u, 0x981abbc7u}, 0},
    {"zpku", "u_s11", {0x1031b454u, 0xae5d76a7u}, 0},
    {"zpku", "u_s12", {0xab786e2fu, 0x50d36314u}, 0},
    {"zpku", "u_s13", {0x4c5ed8eeu, 0x3495bd69u}, 0},
    {"zpku", "u_s14", {0x31375a2eu, 0xec494869u}, 0},
    {"zpku", "u_s15", {0x56c7d46eu, 0x990e4669u}, 0},
    {"zpku", "u_s16", {0x4c5ed8eeu, 0x3495bd69u}, 0},
    {"zpku", "u_s17", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s18", {0x4c5ed8eeu, 0x3495bd69u}, 0},
    {"zpku", "u_s19", {0x524bd153u, 0x701225a3u}, 0},
    {"zpku", "u_s20", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s21", {0xf801e65cu, 0x8c9e30c7u}, 0},
    {"zpku", "u_s22", {0x16c2836eu, 0x7c18bf29u}, 0},
    {"zpku", "u_s23", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s24", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s25", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s26", {0x36f00101u, 0x9ad2a996u}, 0},
    {"zpku", "u_s27", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s28", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s29", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_s30", {0x39ed9167u, 0x3a9823b7u}, 0},
    {"zpku", "u_c1", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c2", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c3", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c4", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c5", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c6", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c7", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c8", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c9", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c10", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c11", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c12", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c13", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c14", {0x39ed9167u, 0x3a9823b7u}, 0},
    {"zpku", "u_c15", {0x39ed9167u, 0x3a9823b7u}, 0},
    {"zpku", "u_c16", {0x39ed9167u, 0x3a9823b7u}, 0},
    {"zpku", "u_c17", {0x39ed9167u, 0x3a9823b7u}, 0},
    {"zpku", "u_c18", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c19", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c20", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_c21", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c24", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_c25", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_c26", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_c27", {0x605fedaeu, 0xb13831e9u}, 0},
    {"zpku", "u_c28", {0x39ed9167u, 0x3a9823b7u}, 0},
    {"zpku", "u_c29", {0x39ed9167u, 0x3a9823b7u}, 0},
    {"zpku", "u_c30", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c31", {0x605fedaeu, 0x3a9823b7u}, 0},
    {"zpku", "u_c32", {0xde28be8fu, 0xe94309bfu}, 0},
    {"zpku", "u_c33", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_c34", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p0", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p1", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p2", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p3", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p4", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p5", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p6", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p7", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p8", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p9", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p10", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p11", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p12", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p13", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p14", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p15", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p16", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p17", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p18", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p19", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p20", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p21", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p22", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p23", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p24", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p25", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p26", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p27", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p28", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p29", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p30", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p31", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p32", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p33", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p34", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p35", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p36", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p37", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p38", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p39", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p40", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p41", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p42", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p43", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p44", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p45", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p46", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p47", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p48", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p49", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p50", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p51", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p52", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p53", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p54", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p55", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p56", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p57", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p58", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p59", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p60", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p61", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p62", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p63", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p64", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p65", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p66", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p67", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p68", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p69", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p70", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p71", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p72", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p73", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p74", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p75", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p76", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p77", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p78", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p79", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p80", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p81", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p82", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p83", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p84", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p85", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p86", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p87", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p88", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p89", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p90", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p91", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p92", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p93", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p94", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p95", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p96", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p97", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p98", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p99", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p100", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p101", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p102", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p103", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p104", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p105", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p106", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p107", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p108", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p109", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p110", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p111", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p112", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p113", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p114", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p115", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p116", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p117", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p118", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p119", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p120", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p121", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p122", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p123", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p124", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p125", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p126", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p127", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p128", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p129", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p130", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p131", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p132", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p133", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p134", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p135", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p136", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p137", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p138", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p139", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p140", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p141", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p142", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p143", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p144", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p145", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p146", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p147", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p148", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p149", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p150", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p151", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p152", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p153", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p154", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p155", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p156", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p157", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p158", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p159", {0x6b1defbbu, 0xaa374bc3u}, 0},
    {"zpku", "u_p160", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p161", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p162", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p163", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p164", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p165", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p166", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p167", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p168", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p169", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p170", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p171", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p172", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p173", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p174", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p175", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p176", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p177", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p178", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p179", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p180", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p181", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p182", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p183", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p184", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p185", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p186", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p187", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p188", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p189", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p190", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p191", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p192", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p193", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p194", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_p195", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p196", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_p197", {0xfaa15fa2u, 0xc4172235u}, 0},
    {"zpku", "u_q0", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_q1", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_q2", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_q3", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_q4", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_q5", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_q6", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_q7", {0xfaa15fa2u, 0xaa374bc3u}, 0},
    {"zpku", "u_q8", {0xca638162u, 0x51bf1687u}, 0},
    {"zpku", "u_q9", {0xfdbe2b47u, 0x90945aa3u}, 0},
    {"zpku", "u_q10", {0xfdbe2b47u, 0x6aa2fbf8u}, 0},
    {"zpku", "u_q11", {0x069d04dcu, 0xdad242c4u}, 0},
    {"zpku", "u_q12", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q13", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q14", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q15", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q16", {0xf69ef988u, 0x36774ef7u}, 0},
    {"zpku", "u_q17", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q18", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q19", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q20", {0xf69ef988u, 0x36774ef7u}, 0},
    {"zpku", "u_q21", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q22", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q23", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q24", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q25", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q26", {0x606f61d7u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q27", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q28", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q29", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q30", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q31", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q32", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q33", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q34", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q35", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q36", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q37", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q38", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q39", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q40", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q41", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q42", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q43", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q44", {0xf69ef988u, 0x36774ef7u}, 0},
    {"zpku", "u_q45", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q46", {0xf69ef988u, 0x36774ef7u}, 0},
    {"zpku", "u_q47", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q48", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_q49", {0xf69ef988u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_r0", {0xf69ef988u, 0x36774ef7u}, 0},
    {"zpku", "u_r1", {0xf69ef988u, 0x36774ef7u}, 0},
    {"zpku", "u_r2", {0x606f61d7u, 0x6c4c7a7bu}, 0},
    {"zpku", "u_r3", {0xfa16d9f0u, 0x563de984u}, 0},
    {"zpku", "u_r4", {0x1cd17b5fu, 0xb8f96280u}, 0},
    {"zpku", "u_r5", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r6", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r7", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r8", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r9", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r10", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r11", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r12", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r13", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r14", {0x1cd17b5fu, 0xb8f96280u}, 0},
    {"zpku", "u_r15", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r16", {0x1cd17b5fu, 0xb8f96280u}, 0},
    {"zpku", "u_r17", {0x1cd17b5fu, 0xb8f96280u}, 0},
    {"zpku", "u_r18", {0x1cd17b5fu, 0xb8f96280u}, 0},
    {"zpku", "u_r19", {0x1cd17b5fu, 0xb8f96280u}, 0},
    {"zpku", "u_r20", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r21", {0x1cd17b5fu, 0x7b968203u}, 0},
    {"zpku", "u_r22", {0x1cd17b5fu, 0x7b968203u}, 0},
    {"zpku", "u_r23", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r24", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r25", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r26", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r27", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r28", {0x1cd17b5fu, 0x7b968203u}, 0},
    {"zpku", "u_r29", {0x1cd17b5fu, 0x7b968203u}, 0},
    {"zpku", "u_r30", {0x1cd17b5fu, 0x7b968203u}, 0},
    {"zpku", "u_r31", {0x1cd17b5fu, 0x7b968203u}, 0},
    {"zpku", "u_r32", {0x1cd17b5fu, 0xb8f96280u}, 0},
    {"zpku", "u_r33", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpku", "u_r34", {0x1cd17b5fu, 0xb8f96280u}, 0},
    {"zpku", "u_r35", {0x8d4a28ebu, 0x7b968203u}, 0},
    {"zpkc", "k0", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k1", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k2", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k3", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k4", {0xeb352c3bu, 0x7e758e6bu}, 0},
    {"zpkc", "k5", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k6", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k7", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k8", {0x80cfac47u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k9", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k10", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k11", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k12", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k13", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k14", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k15", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k16", {0x18ca3c3du, 0x36d4e79du}, 0},
    {"zpkc", "k17", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k18", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k19", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k20", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k21", {0x80cfac47u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k22", {0x80cfac47u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k23", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k24", {0xe5a406c5u, 0x05442865u}, 0},
    {"zpkc", "k25", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k26", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k27", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k28", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k29", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k30", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k31", {0x80cfac47u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k32", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkc", "k33", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k34", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k35", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkc", "k36", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k37", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpkc", "k38", {0x80cfac47u, 0xfd4bcdc5u}, 0},
    {"zpka", "a_base0", {0x296cb8b8u, 0x3e85682au}, 0},
    {"zpka", "a_probe0", {0x296cb8b8u, 0x3e85682au}, 0},
    {"zpka", "a_pk0", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpka", "a_base1", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_probe1", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_pk1", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpka", "a_base2", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_probe2", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_pk2", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpka", "a_base3", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_probe3", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_pk3", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpka", "a_base4", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_probe4", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_pk4", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpka", "a_base5", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_probe5", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_pk5", {0x9915b225u, 0xfd4bcdc5u}, 0},
    {"zpka", "a_base6", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_probe6", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpka", "a_pk6", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkv", "v_base0", {0x296cb8b8u, 0x3e85682au}, 0},
    {"zpkv", "v_probe0", {0x296cb8b8u, 0x3e85682au}, 0},
    {"zpkv", "v_pk0", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkv", "v_base1", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_probe1", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_pk1", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkv", "v_base2", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_probe2", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_pk2", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkv", "v_base3", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_probe3", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_pk3", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkv", "v_base4", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_probe4", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_pk4", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkv", "v_base5", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_probe5", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_pk5", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkv", "v_base6", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_probe6", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_pk6", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkv", "v_base7", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_probe7", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_pk7", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkv", "v_base8", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_probe8", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkv", "v_pk8", {0x80cfac47u, 0x8f36331du}, 0},
    /* round 12: cap_calls.inc (zcap, packet capacity). Deviations: c0_a6, c0_a9, c8_a6, c8_a9 (a fan or
     * polygon from vertex arrays: sisgl.dll sends more triangles than the fan has, in the four-word
     * layout different ones from run to run, report item R12-3). Round 13: c0_clr (a long draw after a
     * glClear that opens the submission) matches: CiukiOS sends sisgl.dll's clear state block (R12-1) */
    {"zcap", "c0_sep", {0x8ff31327u, 0xfaa7d887u}, 0},
    {"zcap", "c0_sepl", {0x108b2517u, 0x2aa38187u}, 0},
    {"zcap", "c0_loops", {0x16a75d41u, 0x008eb5bbu}, 0},
    {"zcap", "c0_clr", {0xf2c06afdu, 0x68f3236du}, 0},
    {"zcap", "c0_asep", {0x8ff31327u, 0xfaa7d887u}, 0},
    {"zcap", "c0_a2x", {0x9d8f66c7u, 0xce095443u}, 0},
    {"zcap", "c0_t", {0xa1b53d27u, 0xcc003ca2u}, 0},
    {"zcap", "c0_m0", {0xa1b53d27u, 0xcc003ca2u}, 0},
    {"zcap", "c0_m1", {0xa1b53d27u, 0xcc003ca2u}, 0},
    {"zcap", "c0_m2", {0xcc555ef9u, 0xe6c80576u}, 0},
    {"zcap", "c0_m3", {0xf86fa3deu, 0x671da721u}, 0},
    {"zcap", "c0_m5", {0x2286e175u, 0xbf364dd5u}, 0},
    {"zcap", "c0_m6", {0x3139304cu, 0xd8c25844u}, 0},
    {"zcap", "c0_m7", {0x7efe7fdcu, 0x6ded6d6cu}, 0},
    {"zcap", "c0_m8", {0x2286e175u, 0xbf364dd5u}, 0},
    {"zcap", "c0_m9", {0x3139304cu, 0xd8c25844u}, 0},
    {"zcap", "c0_pre", {0xae4774f2u, 0x9b9ac1c2u}, 0},
    {"zcap", "c0_spre", {0x88c76280u, 0xfef318c8u}, 0},
    {"zcap", "c0_a0", {0xd795bbb2u, 0xb9e0f442u}, 0},
    {"zcap", "c0_a1", {0xd795bbb2u, 0xb9e0f442u}, 0},
    {"zcap", "c0_a2", {0x70a82713u, 0x6871d688u}, 0},
    {"zcap", "c0_a3", {0x468d1418u, 0xa5cd76e3u}, 0},
    {"zcap", "c0_a5", {0x2286e175u, 0xbf364dd5u}, 0},
    {"zcap", "c0_a6", {0x8ba822cfu, 0x53233840u}, LIT_DEVIATES},
    {"zcap", "c0_a7", {0x538ea92du, 0x11c6539du}, 0},
    {"zcap", "c0_a8", {0x2286e175u, 0xbf364dd5u}, 0},
    {"zcap", "c0_a9", {0xee314cf7u, 0x8a4a57e8u}, LIT_DEVIATES},
    {"zcap", "c0_at", {0xd795bbb2u, 0xb9e0f442u}, 0},
    {"zcap", "c0_e", {0xd795bbb2u, 0xb9e0f442u}, 0},
    {"zcap", "c0_apre", {0x8893fe1eu, 0x39e381fdu}, 0},
    {"zcap", "c1_t", {0xea947c6eu, 0x781f38ffu}, 0},
    {"zcap", "c2_t", {0x256129bcu, 0xae25fe03u}, 0},
    {"zcap", "c3_t", {0x5b9b360du, 0xe07b2bd6u}, 0},
    {"zcap", "c4_t", {0x75a728aeu, 0x9e023647u}, 0},
    {"zcap", "c5_t", {0x74d82711u, 0xb165ba32u}, 0},
    {"zcap", "c6_t", {0x4fcd2641u, 0x558adf18u}, 0},
    {"zcap", "c7_t", {0x658dbd8au, 0xe7f4850bu}, 0},
    {"zcap", "c8_t", {0xc8dd7d2fu, 0xa4374e1bu}, 0},
    {"zcap", "c8_m0", {0xc8dd7d2fu, 0xa4374e1bu}, 0},
    {"zcap", "c8_m1", {0xc8dd7d2fu, 0xa4374e1bu}, 0},
    {"zcap", "c8_m2", {0x45c56984u, 0x6f793a35u}, 0},
    {"zcap", "c8_m3", {0x85f51b1du, 0x5ce7eb80u}, 0},
    {"zcap", "c8_m5", {0x412f0ffcu, 0x340aa3ccu}, 0},
    {"zcap", "c8_m6", {0x462b0599u, 0xb6fd46bdu}, 0},
    {"zcap", "c8_m7", {0x506a380fu, 0x6b3a72c3u}, 0},
    {"zcap", "c8_m8", {0x412f0ffcu, 0x340aa3ccu}, 0},
    {"zcap", "c8_m9", {0x462b0599u, 0xb6fd46bdu}, 0},
    {"zcap", "c8_pts", {0x2d9d54c9u, 0xd20e9c0eu}, 0},
    {"zcap", "c8_pre", {0x84707236u, 0x20470e3au}, 0},
    {"zcap", "c8_spre", {0xdd494e71u, 0xe724cfe5u}, 0},
    {"zcap", "c8_a0", {0x3bbab979u, 0x568092e9u}, 0},
    {"zcap", "c8_a1", {0x3bbab979u, 0x568092e9u}, 0},
    {"zcap", "c8_a2", {0x783f23cbu, 0x4d48ce36u}, 0},
    {"zcap", "c8_a3", {0x8445731eu, 0x81f01f0fu}, 0},
    {"zcap", "c8_a5", {0x9d23d27cu, 0xbafe744cu}, 0},
    {"zcap", "c8_a6", {0x2892e5bfu, 0x99c51dc7u}, LIT_DEVIATES},
    {"zcap", "c8_a7", {0xd5e668e7u, 0x7ab2ff77u}, 0},
    {"zcap", "c8_a8", {0x9d23d27cu, 0xbafe744cu}, 0},
    {"zcap", "c8_a9", {0x2892e5bfu, 0x99c51dc7u}, LIT_DEVIATES},
    {"zcap", "c8_at", {0x3bbab979u, 0x568092e9u}, 0},
    {"zcap", "c8_e", {0x3bbab979u, 0x568092e9u}, 0},
    {"zcap", "c8_apre", {0x71ec37ceu, 0x132b5b7eu}, 0},
    {"zcap", "c0_list", {0x3bac59b8u, 0x550f0dedu}, 0},
    /* round 12: ext_calls.inc (zsgis, GL_SGIS_multitexture as sisgl.dll) */
    {"zsgis", "g0", {0xf0e4e9c3u, 0x2026c406u}, 0},
    {"zsgis", "g1", {0xf0e4e9c3u, 0x2026c406u}, 0},
    {"zsgis", "g2", {0xcf535363u, 0xe6823626u}, 0},
    {"zsgis", "g3", {0xcf535363u, 0xe6823626u}, 0},
    {"zsgis", "g4", {0x1c07b0e0u, 0x20dca0c9u}, 0},
    {"zsgis", "g5", {0xf0e4e9c3u, 0x2026c406u}, 0},
    {"zsgis", "g6", {0x6eba427fu, 0xf0cedd84u}, 0},
    {"zsgis", "g7", {0xf0e4e9c3u, 0x2026c406u}, 0},
    /* round 12: px_calls.inc (zpkm: copy-texture calls, pixel calls in error cases and with an invalid
     * raster position, the colour matrix mode). Deviations: m_probe12, m_pk12 (sisgl.dll draws a
     * glBitmap at an invalid raster position, round 8: not copied); m_pk13, m_pk15, m_pk16 (sisgl.dll
     * has no GL_ARB_imaging: glMatrixMode(GL_COLOR) is GL_INVALID_ENUM and the matrix calls after it
     * act on the model-view, which closes the packet; CiukiOS keeps Mesa's colour matrix, report
     * item R12-7) */
    {"zpkm", "m_base0", {0x296cb8b8u, 0x3e85682au}, 0},
    {"zpkm", "m_probe0", {0x296cb8b8u, 0x3e85682au}, 0},
    {"zpkm", "m_pk0", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkm", "m_base1", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe1", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk1", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkm", "m_base2", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe2", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk2", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkm", "m_base3", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe3", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk3", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkm", "m_base4", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe4", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk4", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkm", "m_base5", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe5", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk5", {0x54db0f65u, 0x578f2ac5u}, 0},
    {"zpkm", "m_base6", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe6", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk6", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkm", "m_base7", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe7", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk7", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkm", "m_base8", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe8", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk8", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkm", "m_base9", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe9", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk9", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkm", "m_base10", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe10", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk10", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkm", "m_base11", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe11", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk11", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkm", "m_base12", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe12", {0x8a420b54u, 0x09ab3e49u}, LIT_DEVIATES},
    {"zpkm", "m_pk12", {0xec513f58u, 0x6ba001d9u}, LIT_DEVIATES},
    {"zpkm", "m_base13", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe13", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk13", {0x9915b225u, 0xfd4bcdc5u}, LIT_DEVIATES},
    {"zpkm", "m_base14", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe14", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk14", {0x80cfac47u, 0x8f36331du}, 0},
    {"zpkm", "m_base15", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe15", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk15", {0x9915b225u, 0xfd4bcdc5u}, LIT_DEVIATES},
    {"zpkm", "m_base16", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_probe16", {0x0154c695u, 0xbb8d5d8bu}, 0},
    {"zpkm", "m_pk16", {0x9915b225u, 0xfd4bcdc5u}, LIT_DEVIATES},
    /* round 13: cap_calls.inc (zclb, positions after a clear and after lighting; items R12-1, R12-2).
     * Deviations: b_mid, b_mid2, b_midst (a draw after a glClear in the middle of a submission:
     * sisgl.dll reopens the packet with only the registers that changed, none or the blend words,
     * where CiukiOS sends its complete state block; report item R13-1) */
    {"zclb", "b_l0", {0x64d71feeu, 0xbe0a62e5u}, 0},
    {"zclb", "b_l1", {0x8c1ec629u, 0x742652d4u}, 0},
    {"zclb", "b_l2", {0x3d9e0ba3u, 0xf2942bdcu}, 0},
    {"zclb", "b_blend", {0xa9afd202u, 0x0d0ae551u}, 0},
    {"zclb", "b_alpha", {0x0ec79ad4u, 0xaef73fa3u}, 0},
    {"zclb", "b_fog", {0x4ec17f72u, 0xb6a94badu}, 0},
    {"zclb", "b_bpts", {0x4eb78b2au, 0xe73dcaa1u}, 0},
    {"zclb", "b_bpts2", {0x936162e7u, 0xf4be1b08u}, 0},
    {"zclb", "b_apts", {0x8e413da2u, 0x70d89a09u}, 0},
    {"zclb", "b_apts2", {0x466ff671u, 0x233a96dau}, 0},
    {"zclb", "b_depth", {0xab60c4fcu, 0x3e703e47u}, 0},
    {"zclb", "b_sc", {0x6dc6d10cu, 0x69995587u}, 0},
    {"zclb", "b_cc", {0x74cb78a7u, 0xeff357d4u}, 0},
    {"zclb", "b_mid", {0xc698b949u, 0xccdab419u}, LIT_DEVIATES},
    {"zclb", "b_mid2", {0xc698b949u, 0xccdab419u}, LIT_DEVIATES},
    {"zclb", "b_midst", {0x2223d120u, 0xca33346cu}, LIT_DEVIATES},
    {"zclb", "b_l3", {0x88f476e0u, 0x6fc17e8bu}, 0},
    {"zclb", "b_l6", {0xfaeac4d8u, 0x263d1490u}, 0},
    {"zclb", "u_l0", {0xd92624e1u, 0x878c8986u}, 0},
    {"zclb", "u_l1", {0x230ad887u, 0xe7318a9cu}, 0},
    {"zclb", "u_l2", {0xeefa9d83u, 0x39e523d0u}, 0},
    {"zclb", "u_clr", {0xc22fd65cu, 0x37ee13a5u}, 0},
    {"zclb", "u_2l", {0x780fa432u, 0x0837633eu}, 0},
    {"zclb", "u_chg", {0x780fa432u, 0x0837633eu}, 0},
    {"zclb", "u_none", {0x780fa432u, 0x0837633eu}, 0},
};

/* Every computed GL value is rounded to single precision after each operation, so the i386 harness
 * (x87, which evaluates float expressions in extended precision) and the host Mesa test (SSE) pass
 * the drivers the same floats. */
static float lit_r(float x)
{
    volatile float v = x;
    return v;
}
static void lit_tri(LIT_TABLE)
{
    (void)tbl;
    glBegin(4);
    glColor4f(0.75f, 0.5f, 0.25f, 0.625f); glNormal3f(0.6f, 0.0f, 0.8f); glVertex3f(-0.5f, -0.5f, 0.25f);
    glColor4f(0.25f, 0.75f, 0.5f, 0.375f); glNormal3f(0.0f, 0.6f, 0.8f); glVertex3f(0.5f, -0.5f, 0.0f);
    glColor4f(0.5f, 0.25f, 0.75f, 0.875f); glNormal3f(0.0f, 0.0f, 1.0f); glVertex3f(0.0f, 0.5f, -0.25f);
    glEnd();
}
static void lit_v4(LIT_TABLE, int light, int pname, float a, float b, float c, float d)
{
    (void)tbl;
    float v[4] = {a, b, c, d};
    glLightfv(0x4000 + light, pname, v);
}
static void mat_v4(LIT_TABLE, int face, int pname, float a, float b, float c, float d)
{
    (void)tbl;
    float v[4] = {a, b, c, d};
    glMaterialfv(face, pname, v);
}
/* Light l with parameters derived from l, so the per-light register block can be located. */
static void lit_light(LIT_TABLE, int l, int positional)
{
    (void)tbl;
    float k = (float)(l + 1) / 16.0f;
    lit_v4(tbl, l, 0x1200, 0.0625f + k, 0.125f + k, 0.1875f + k, 0.25f + k);   /* ambient */
    lit_v4(tbl, l, 0x1201, 0.3125f + k, 0.375f + k, 0.4375f + k, 0.5f + k);    /* diffuse */
    lit_v4(tbl, l, 0x1202, 0.5625f + k, 0.625f + k, 0.6875f + k, 0.75f + k);   /* specular */
    lit_v4(tbl, l, 0x1203, 1.0f + k, 2.0f + k, 3.0f + k, positional ? 1.0f : 0.0f); /* position */
    glEnable(0x4000 + l);
}
static void lit_reset(LIT_TABLE)
{
    (void)tbl;
    static const float amb[4] = {0.2f, 0.2f, 0.2f, 1.0f};
    for (int l = 0; l < 8; l++) glDisable(0x4000 + l);
    glLightModelfv(0x0B53, amb);
    glLightModeli(0x0B51, 0); glLightModeli(0x0B52, 0); glLightModeli(0x81F8, 0x81F9);
    mat_v4(tbl, 0x0408, 0x1200, 0.2f, 0.2f, 0.2f, 1.0f);
    mat_v4(tbl, 0x0408, 0x1201, 0.8f, 0.8f, 0.8f, 1.0f);
    mat_v4(tbl, 0x0408, 0x1202, 0.0f, 0.0f, 0.0f, 1.0f);
    mat_v4(tbl, 0x0408, 0x1600, 0.0f, 0.0f, 0.0f, 1.0f);
    glMaterialf(0x0408, 0x1601, 0.0f);
    glDisable(0x0B57); glDisable(0x0BA1); glDisable(0x803A);
    glMatrixMode(0x1700); glLoadIdentity();
}
static int run_lit(LIT_TABLE, const char *scene)
{
    (void)tbl;
    if (strcmp(scene, "zlit")) return 0;
    glEnable(0x0B50);
    mark("l_none"); lit_tri(tbl); glFinish();
    mark("l_dir0_default"); glEnable(0x4000); lit_tri(tbl); glFinish();
    glDisable(0x4000);
    mark("l_dir0"); lit_light(tbl, 0, 0); lit_tri(tbl); glFinish();
    mark("l_pos0"); lit_light(tbl, 0, 1); lit_tri(tbl); glFinish();
    mark("l_att"); glLightf(0x4000, 0x1207, 2.0f); glLightf(0x4000, 0x1208, 0.5f); glLightf(0x4000, 0x1209, 0.25f);
    lit_tri(tbl); glFinish();
    mark("l_spot"); lit_v4(tbl, 0, 0x1204, 0.0f, 0.0f, -1.0f, 0.0f); glLightf(0x4000, 0x1206, 45.0f);
    glLightf(0x4000, 0x1205, 8.0f); lit_tri(tbl); glFinish();
    mark("l_spot_dir"); lit_light(tbl, 0, 0); lit_tri(tbl); glFinish();
    lit_reset(tbl);
    for (int l = 0; l < 8; l++) {
        char name[32]; snprintf(name, sizeof name, "l_only%d", l);
        lit_reset(tbl);
        mark(name); lit_light(tbl, l, l & 1); lit_tri(tbl); glFinish();
    }
    lit_reset(tbl);
    mark("l_all8"); for (int l = 0; l < 8; l++) lit_light(tbl, l, l & 1); lit_tri(tbl); glFinish();
    lit_reset(tbl);
    lit_light(tbl, 0, 0);
    mark("l_mat");
    mat_v4(tbl, 0x0408, 0x1200, 0.03125f, 0.0625f, 0.09375f, 0.125f);
    mat_v4(tbl, 0x0408, 0x1201, 0.15625f, 0.1875f, 0.21875f, 0.25f);
    mat_v4(tbl, 0x0408, 0x1202, 0.28125f, 0.3125f, 0.34375f, 0.375f);
    mat_v4(tbl, 0x0408, 0x1600, 0.40625f, 0.4375f, 0.46875f, 0.5f);
    glMaterialf(0x0408, 0x1601, 10.0f);
    lit_tri(tbl); glFinish();
    {
        static const float shin[] = {0.0f, 1.0f, 0.5f, 5.0f, 64.0f, 128.0f};
        for (unsigned i = 0; i < sizeof shin / sizeof shin[0]; i++) {
            char name[32]; snprintf(name, sizeof name, "l_shin%u", i);
            mark(name); glMaterialf(0x0408, 0x1601, shin[i]); lit_tri(tbl); glFinish();
        }
    }
    {
        static const float amb[4] = {0.3f, 0.4f, 0.5f, 0.6f};
        mark("l_scene_amb"); glLightModelfv(0x0B53, amb); lit_tri(tbl); glFinish();
    }
    mark("l_local"); glLightModeli(0x0B51, 1); lit_tri(tbl); glFinish();
    glLightModeli(0x0B51, 0);
    mark("l_two"); glLightModeli(0x0B52, 1);
    mat_v4(tbl, 0x0405, 0x1201, 0.9f, 0.1f, 0.2f, 0.3f); lit_tri(tbl); glFinish();
    glLightModeli(0x0B52, 0);
    mark("l_sep"); glLightModeli(0x81F8, 0x81FA); lit_tri(tbl); glFinish();
    glLightModeli(0x81F8, 0x81F9);
    lit_reset(tbl);
    lit_light(tbl, 0, 1);
    {
        static const int modes[] = {0x1602, 0x1201, 0x1200, 0x1202, 0x1600};
        static const char *names[] = {"l_cm_ad", "l_cm_d", "l_cm_a", "l_cm_s", "l_cm_e"};
        glEnable(0x0B57);
        for (unsigned i = 0; i < 5; i++) {
            mark(names[i]); glColorMaterial(0x0408, modes[i]); lit_tri(tbl); glFinish();
        }
        mark("l_cm_front"); glColorMaterial(0x0404, 0x1602); lit_tri(tbl); glFinish();
        glDisable(0x0B57); glColorMaterial(0x0408, 0x1602);
    }
    lit_reset(tbl);
    mark("l_mv"); glMatrixMode(0x1700); glLoadIdentity(); glTranslatef(0.25f, -0.125f, -0.5f);
    glRotatef(30.0f, 0.0f, 0.0f, 1.0f); lit_light(tbl, 0, 1); lit_tri(tbl); glFinish();
    mark("l_scale"); glScalef(2.0f, 0.5f, 1.5f); lit_tri(tbl); glFinish();
    mark("l_normalize"); glEnable(0x0BA1); lit_tri(tbl); glFinish();
    glDisable(0x0BA1);
    mark("l_rescale"); glEnable(0x803A); lit_tri(tbl); glFinish();
    lit_reset(tbl);
    lit_light(tbl, 0, 0);
    mark("l_flat"); glShadeModel(0x1D00); lit_tri(tbl); glFinish();
    glShadeModel(0x1D01);
    mark("l_lines"); glBegin(1);
    glNormal3f(0.6f, 0.0f, 0.8f); glVertex3f(-0.5f, 0.0f, 0.0f); glNormal3f(0.0f, 0.0f, 1.0f); glVertex3f(0.5f, 0.0f, 0.0f);
    glEnd(); glFinish();
    mark("l_points"); glBegin(0); glNormal3f(0.0f, 0.6f, 0.8f); glVertex3f(0.0f, 0.0f, 0.0f); glEnd(); glFinish();
    {
        float c[4] = {0.25f, 0.5f, 0.75f, 1};
        glEnable(0x0B60); glFogfv(0x0B66, c); glFogi(0x0B65, 0x2601); glFogf(0x0B63, 1.0f); glFogf(0x0B64, 5.0f);
        mark("l_fog"); lit_tri(tbl); glFinish();
        glDisable(0x0B60);
    }
    {
        static uint32_t texels[16];
        unsigned t;
        for (int i = 0; i < 16; i++) texels[i] = 0xFF000000u | (uint32_t)i * 0x00101010u;
        glGenTextures(1, &t); glBindTexture(0x0DE1, (int)t);
        glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
        glTexImage2D(0x0DE1, 0, 4, 4, 4, 0, 0x1908, 0x1401, texels);
        glEnable(0x0DE1);
        mark("l_tex"); glBegin(4);
        glTexCoord2f(0, 0); glNormal3f(0.6f, 0.0f, 0.8f); glVertex3f(-0.5f, -0.5f, 0);
        glTexCoord2f(1, 0); glNormal3f(0.0f, 0.6f, 0.8f); glVertex3f(0.5f, -0.5f, 0);
        glTexCoord2f(0, 1); glNormal3f(0.0f, 0.0f, 1.0f); glVertex3f(0, 0.5f, 0);
        glEnd(); glFinish();
        glDisable(0x0DE1);
    }
    mark("l_off"); glDisable(0x0B50); lit_tri(tbl); glFinish();
    return 1;
}
/* Round 9, zlit2: the arithmetic of the words zlit located (cutoff cosine, eye-space position and
 * spot direction under a model-view, colour conversions at their boundaries, the lit layouts with
 * textures and colour material, GL_RESCALE_NORMAL). */
static int run_lit2(LIT_TABLE, const char *scene)
{
    (void)tbl;
    static const float cut[] = {0.0f, 1.0f, 7.5f, 10.0f, 22.5f, 30.0f, 33.3f, 45.0f, 60.0f, 72.0f, 89.0f, 89.99f,
                                90.0f, 0.1f, 5.0f, 12.345f, 37.0f, 53.0f, 66.6f, 81.0f};
    char name[48];
    if (strcmp(scene, "zlit2")) return 0;
    glEnable(0x0B50);
    lit_reset(tbl);
    for (unsigned i = 0; i < sizeof cut / sizeof cut[0]; i++) {
        snprintf(name, sizeof name, "m_cut%u", i);
        lit_light(tbl, 0, 1); glLightf(0x4000, 0x1206, cut[i]);
        mark(name); lit_tri(tbl); glFinish();
    }
    /* a directional light with a cutoff of 90 (dropped), then 90.5 (refused: the cutoff stays 90) */
    glLightf(0x4000, 0x1206, 90.0f); lit_light(tbl, 0, 0);
    mark("m_dir_cut90"); lit_tri(tbl); glFinish();
    glLightf(0x4000, 0x1206, 90.5f);
    LIT_EXPECT_ERROR(0x0501); /* GL_INVALID_VALUE: the ICD too keeps the cutoff of 90 (no enable bit) */
    mark("m_dir_cut905"); lit_tri(tbl); glFinish();
    glLightf(0x4000, 0x1206, 180.0f);
    /* positions and spot directions under model-views; the light is specified under each */
    {
        static const float pos[][4] = {{1.0f, 2.0f, 3.0f, 1.0f}, {0.3f, -0.7f, 0.11f, 1.0f}, {-2.5f, 0.125f, 9.0f, 0.0f},
                                       {0.1f, 0.2f, 0.3f, 0.0f}, {5.0f, -3.0f, 1.0f, 2.0f}};
        static const float dir[][3] = {{0.0f, 0.0f, -1.0f}, {0.3f, 0.4f, -0.5f}, {1.0f, -2.0f, 0.25f}, {-0.1f, 0.0f, 0.7f},
                                       {0.6f, 0.6f, 0.6f}};
        for (unsigned m = 0; m < 4; m++) {
            for (unsigned i = 0; i < 5; i++) {
                glMatrixMode(0x1700); glLoadIdentity();
                if (m == 1) { glTranslatef(0.25f, -0.125f, -0.5f); glRotatef(30.0f, 0.0f, 0.0f, 1.0f); }
                if (m == 2) { glRotatef(17.0f, 0.3f, 0.5f, 0.8f); glScalef(1.5f, 0.75f, 2.0f); glTranslatef(0.1f, 0.2f, -0.3f); }
                if (m == 3) { glScalef(2.0f, 2.0f, 2.0f); glRotatef(-41.0f, 1.0f, 0.0f, 0.0f); }
                lit_v4(tbl, 0, 0x1203, pos[i][0], pos[i][1], pos[i][2], pos[i][3]);
                lit_v4(tbl, 0, 0x1204, dir[i][0], dir[i][1], dir[i][2], 0.0f);
                glLightf(0x4000, 0x1206, pos[i][3] != 0.0f ? 30.0f : 180.0f);
                snprintf(name, sizeof name, "m_mv%u_%u", m, i);
                mark(name); lit_tri(tbl); glFinish();
            }
        }
        glMatrixMode(0x1700); glLoadIdentity();
    }
    /* colour conversions: light colours (any range), scene ambient, materials and their alphas */
    lit_reset(tbl);
    lit_light(tbl, 0, 0);
    for (unsigned k = 0; k < 64; k++) {
        float a = lit_r((float)(k * 4 + 1) / 255.0f), b = lit_r(lit_r((float)k * 0.0377f) - 0.6f);
        float c = nextafterf(lit_r((float)(k * 4) / 255.0f), 2.0f), d = lit_r(lit_r((float)k / 7.0f) - 2.0f);
        float e = nextafterf(lit_r((float)(k * 4 + 3) / 255.0f), -1.0f);
        lit_v4(tbl, 0, 0x1200, b, c, d, a);
        lit_v4(tbl, 0, 0x1201, a, e, b, d);
        lit_v4(tbl, 0, 0x1202, d, a, e, c);
        { float amb[4] = {e, b, a, c}; glLightModelfv(0x0B53, amb); }
        mat_v4(tbl, 0x0408, 0x1200, c, d, a, e);
        mat_v4(tbl, 0x0408, 0x1201, e, a, b, a);
        mat_v4(tbl, 0x0408, 0x1202, a, b, c, e);
        mat_v4(tbl, 0x0408, 0x1600, b, e, d, c);
        glMaterialf(0x0408, 0x1601, (float)k * 2.03f);
        snprintf(name, sizeof name, "m_col%u", k);
        mark(name); lit_tri(tbl); glFinish();
    }
    lit_reset(tbl);
    lit_light(tbl, 0, 1);
    /* two-sided with GL_CW front faces */
    glLightModeli(0x0B52, 1); glFrontFace(0x0900);
    mat_v4(tbl, 0x0404, 0x1201, 0.1f, 0.2f, 0.3f, 0.4f); mat_v4(tbl, 0x0405, 0x1201, 0.9f, 0.8f, 0.7f, 0.6f);
    mark("m_two_cw"); lit_tri(tbl); glFinish();
    glFrontFace(0x0901); glLightModeli(0x0B52, 0);
    lit_reset(tbl);
    lit_light(tbl, 0, 1);
    /* rescale: identity, uniform scale, non-uniform scale */
    glEnable(0x803A);
    mark("m_rescale_id"); lit_tri(tbl); glFinish();
    glScalef(2.0f, 2.0f, 2.0f);
    mark("m_rescale_s2"); lit_tri(tbl); glFinish();
    glDisable(0x803A);
    mark("m_norescale_s2"); lit_tri(tbl); glFinish();
    glLoadIdentity();
    /* layouts: colour material with a texture, two textures, two textures with colour material */
    {
        static uint32_t texels[16];
        unsigned t[2];
        for (int i = 0; i < 16; i++) texels[i] = 0xFF000000u | (uint32_t)i * 0x00101010u;
        glGenTextures(2, t);
        for (int u = 0; u < 2; u++) {
            LIT_ACT(0x84C0 + u);
            glBindTexture(0x0DE1, (int)t[u]);
            glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
            glTexImage2D(0x0DE1, 0, 4, 4, 4, 0, 0x1908, 0x1401, texels);
        }
        LIT_ACT(0x84C0); glEnable(0x0DE1);
        glEnable(0x0B57);
        mark("m_cm_tex"); glBegin(4);
        for (int k = 0; k < 3; k++) {
            glColor4f(0.25f * k, 0.5f, 0.75f, 1.0f); glTexCoord2f((float)k, 0.5f); glNormal3f(0.0f, 0.6f, 0.8f);
            glVertex3f(k == 1 ? 0.5f : -0.5f, k == 2 ? 0.5f : -0.5f, 0);
        }
        glEnd(); glFinish();
        glDisable(0x0B57);
        LIT_ACT(0x84C1); glEnable(0x0DE1);
        mark("m_tex2"); glBegin(4);
        for (int k = 0; k < 3; k++) {
            LIT_MTC(0x84C0, (float)k, 0.25f); LIT_MTC(0x84C1, 0.5f, (float)k); glNormal3f(0.6f, 0.0f, 0.8f);
            glVertex3f(k == 1 ? 0.5f : -0.5f, k == 2 ? 0.5f : -0.5f, 0);
        }
        glEnd(); glFinish();
        glEnable(0x0B57);
        mark("m_cm_tex2"); glBegin(4);
        for (int k = 0; k < 3; k++) {
            glColor4f(0.5f, 0.25f * k, 0.75f, 0.5f); LIT_MTC(0x84C0, (float)k, 0.25f); LIT_MTC(0x84C1, 0.5f, (float)k);
            glNormal3f(0.6f, 0.0f, 0.8f); glVertex3f(k == 1 ? 0.5f : -0.5f, k == 2 ? 0.5f : -0.5f, 0);
        }
        glEnd(); glFinish();
        glDisable(0x0B57);
        glDisable(0x0DE1); LIT_ACT(0x84C0); glDisable(0x0DE1);
    }
    /* unlit draws after lighting: the words the ICD leaves in 0x9400/0x9A00/0x9A04 */
    lit_reset(tbl);
    lit_light(tbl, 0, 0); lit_light(tbl, 2, 1);
    glLightModeli(0x0B51, 1); glEnable(0x0BA1);
    mark("m_lit_before_off"); lit_tri(tbl); glFinish();
    glDisable(0x0B50);
    mark("m_off_after"); lit_tri(tbl); glFinish();
    glEnable(0x0B57); glEnable(0x0B50); glColorMaterial(0x0408, 0x1201);
    mark("m_cm_d_fresh"); lit_tri(tbl); glFinish();
    glDisable(0x0B50);
    mark("m_off_after_cm"); lit_tri(tbl); glFinish();
    return 1;
}
/* zlitv: glMaterialfv between glBegin and glEnd on points, as zvc/v_lit (emission (v, v, v, 1) and
 * diffuse (0, 0, 0, v) per point, the default normal), with GL's initial light 0 and with a
 * positional light; the values are the steps k / 16, values around 0.25/0.5/0.75 and out of range. */
static int run_litv(LIT_TABLE, const char *scene)
{
    static const float vals[] = {0.0f, 0.0625f, 0.125f, 0.1875f, 0.25f, 0.3125f, 0.375f, 0.4375f, 0.5f, 0.5625f,
                                 0.625f, 0.6875f, 0.75f, 0.8125f, 0.875f, 0.9375f, 1.0f, 0.24999999f, 0.50000006f,
                                 0.7500005f, 0.0039215689f, 0.99607843f, -0.5f, -1.5f, 1.5f, 2.0f};
    if (strcmp(scene, "zlitv")) return 0;
    glEnable(0x0B50);
    for (unsigned pass = 0; pass < 2; pass++) {
        lit_reset(tbl);
        if (pass) lit_light(tbl, 0, 1);
        else glEnable(0x4000);
        mark(pass ? "v_lit_pos" : "v_lit");
        glBegin(0);
        for (unsigned i = 0; i < sizeof vals / sizeof vals[0]; i++) {
            float v = vals[i], e[4] = {v, v, v, 1}, d[4] = {0, 0, 0, v};
            glMaterialfv(0x0408, 0x1600, e); glMaterialfv(0x0408, 0x1201, d);
            glVertex3f(lit_r(lit_r((float)i / 32.0f) - 0.4f), 0.1f * (float)pass, 0);
        }
        glEnd(); glFinish();
    }
    glDisable(0x0B50);
    return 1;
}
/* zlitcm: which GL calls between glColorMaterial and a draw make sisgl.dll take the new mode (it
 * keeps the colour-material sources of its last lighting validation, Section 5.1). Each probe k: a
 * draw with GL_AMBIENT_AND_DIFFUSE after a light-colour change (which validates), glColorMaterial
 * (GL_DIFFUSE), the probed call (a real state change), a draw; then the change is undone. */
static void cm_probe(LIT_TABLE, unsigned k, int undo)
{
    float a[4] = {0.5f, 0.25f, 0.125f, 1.0f}, z[4] = {0.0f, 0.0f, 0.0f, 1.0f}, d[4] = {0.3125f, 0.375f, 0.4375f, 0.5f};
    float p0[4] = {1.0f, 2.0f, 3.0f, 1.0f}, p1[4] = {-1.0f, 0.5f, 2.0f, 1.0f}, sd[4] = {0.0f, 0.0f, -1.0f, 0.0f};
    float sd1[4] = {0.0f, -1.0f, 0.0f, 0.0f}, sp[4] = {0.5625f, 0.625f, 0.6875f, 0.75f}, am[4] = {0.0625f, 0.125f, 0.1875f, 0.25f};
    float ma[4] = {0.2f, 0.2f, 0.2f, 1.0f}, ms[4] = {0.0f, 0.0f, 0.0f, 1.0f}, mam[4] = {0.2f, 0.2f, 0.2f, 1.0f};
    switch (k) {
    case 0: break;
    case 1: lit_v4(tbl, 0, 0x1200, undo ? am[0] : 0.5f, am[1], am[2], am[3]); break;      /* light ambient */
    case 2: lit_v4(tbl, 0, 0x1202, undo ? sp[0] : 0.1f, sp[1], sp[2], sp[3]); break;      /* light specular */
    case 3: lit_v4(tbl, 0, 0x1201, undo ? d[0] : 0.9f, d[1], d[2], d[3]); break;          /* light diffuse */
    case 4: glLightfv(0x4000, 0x1203, undo ? p0 : p1); break;                             /* position */
    case 5: glLightfv(0x4000, 0x1204, undo ? sd : sd1); break;                            /* spot direction */
    case 6: glLightf(0x4000, 0x1205, undo ? 0.0f : 4.0f); break;                          /* spot exponent */
    case 7: glLightf(0x4000, 0x1206, undo ? 180.0f : 40.0f); break;                       /* spot cutoff */
    case 8: glLightf(0x4000, 0x1207, undo ? 1.0f : 2.0f); break;                          /* attenuation */
    case 9: if (undo) glDisable(0x4001); else glEnable(0x4001); break;                    /* a second light */
    case 10: glLightModeli(0x0B52, undo ? 0 : 1); break;                                  /* two-sided */
    case 11: glLightModeli(0x0B51, undo ? 0 : 1); break;                                  /* local viewer */
    case 12: glLightModeli(0x81F8, undo ? 0x81F9 : 0x81FA); break;                        /* colour control */
    case 13: glLightModelfv(0x0B53, undo ? mam : a); break;                               /* model ambient */
    case 14: glMaterialfv(0x0408, 0x1200, undo ? ma : a); break;                          /* material ambient */
    case 15: glMaterialfv(0x0408, 0x1202, undo ? ms : a); break;                          /* material specular */
    case 16: glMaterialfv(0x0408, 0x1600, undo ? z : a); break;                           /* material emission */
    case 17: glMaterialf(0x0408, 0x1601, undo ? 0.0f : 9.0f); break;                      /* shininess */
    case 18: if (undo) glDisable(0x0BA1); else glEnable(0x0BA1); break;                   /* normalize */
    case 19: if (undo) glDisable(0x803A); else glEnable(0x803A); break;                   /* rescale normal */
    case 20: glFrontFace(undo ? 0x0901 : 0x0900); break;
    case 21: glShadeModel(undo ? 0x1D01 : 0x1D00); break;
    case 22: if (!undo) { glDisable(0x0B50); glEnable(0x0B50); } break;                   /* lighting off, on */
    case 23: if (!undo) { glDisable(0x0B57); glEnable(0x0B57); } break;                   /* colour material off, on */
    case 24: if (undo) glDisable(0x0B60); else glEnable(0x0B60); break;                   /* fog */
    case 25: if (undo) glDisable(0x0B44); else glEnable(0x0B44); break;                   /* culling (back faces) */
    case 26: if (undo) glDisable(0x0BE2); else glEnable(0x0BE2); break;                   /* blend */
    case 27: if (undo) glDisable(0x0B71); else glEnable(0x0B71); break;                   /* depth test */
    case 28: if (!undo) { glPushAttrib(0x40); glPopAttrib(); } break;                     /* GL_LIGHTING_BIT */
    case 29: glMatrixMode(0x1700); glLoadIdentity(); if (!undo) glRotatef(10.0f, 0.0f, 0.0f, 1.0f); break;
    case 30: glColorMask(1, 1, 1, undo ? 1 : 0); break;
    case 31: lit_v4(tbl, 1, 0x1201, undo ? 0.0f : 0.7f, 0.5f, 0.5f, 1.0f); break;         /* light 1 (off) diffuse */
    case 32: glMaterialfv(0x0404, 0x1201, undo ? d : a); break;                           /* front diffuse */
    case 33: glColorMaterial(undo ? 0x0408 : 0x0404, 0x1201); break;                      /* face */
    case 34: if (undo) glDisable(0x4000); else { glDisable(0x4000); glEnable(0x4000); } break;
    case 35: glViewport(0, 0, undo ? 256 : 64, undo ? 256 : 64); break;            /* round 10: a change in both harnesses */
    }
}
#define LIT_CM_PROBES 36u
static int run_litcm(LIT_TABLE, const char *scene)
{
    char name[32];
    if (strcmp(scene, "zlitcm")) return 0;
    glEnable(0x0B50);
    lit_reset(tbl);
    lit_light(tbl, 0, 1);
    glEnable(0x0B57);
    for (unsigned k = 0; k < LIT_CM_PROBES; k++) {
        glColorMaterial(0x0408, 0x1602);
        lit_v4(tbl, 0, 0x1201, 0.9f, 0.375f, 0.4375f, 0.5f);       /* validates */
        lit_v4(tbl, 0, 0x1201, 0.3125f, 0.375f, 0.4375f, 0.5f);
        snprintf(name, sizeof name, "cm_base%u", k);
        mark(name); lit_tri(tbl); glFinish();
        glColorMaterial(0x0408, 0x1201);
        cm_probe(tbl, k, 0);
        snprintf(name, sizeof name, "cm_probe%u", k);
        mark(name); lit_tri(tbl); glFinish();
        cm_probe(tbl, k, 1);
        if (k == 34) glEnable(0x4000);
    }
    glDisable(0x0B57);
    glDisable(0x0B50);
    return 1;
}
#include "lit_calls.inc"   /* round 10: zlitva, zlitcm2 */
#include "pkt_calls.inc"   /* round 11: zpkt, zpku */
#include "cap_calls.inc"   /* round 12: zcap; round 13: zclb */
#include "ext_calls.inc"   /* round 12: zsgis */
#include "px_calls.inc"    /* round 12: zpkm */
static int lit_scenes(LIT_TABLE, const char *scene)
{
    return run_lit(tbl, scene) || run_lit2(tbl, scene) || run_litv(tbl, scene) || run_litcm(tbl, scene) ||
           run_litva(tbl, scene) || run_litcm2(tbl, scene) || run_litpk(tbl, scene) || run_cap(tbl, scene) ||
           run_sgis(tbl, scene) || run_px(tbl, scene) || run_clb(tbl, scene);
}
