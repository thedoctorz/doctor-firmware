FORCE_COMMON_ALLOCATION

SECTIONS {
    /* The loader finds the entry point relative to .text: keep it first, at 0. */
    .text 0x00000000 : ALIGN(4) {
        *(EXCLUDE_FILE(*.extapps/nfc*:* *.extapps/nfc*/*nfc_scene_*.o *liblfrfid.a:*
                       *.extapps/passy/*:*.o *.extapps/picopass/*:*.o
                       *.extapps/passy/scenes/* *.extapps/picopass/scenes/*) .text
          EXCLUDE_FILE(*.extapps/nfc*:* *.extapps/nfc*/*nfc_scene_*.o *liblfrfid.a:*
                       *.extapps/passy/*:*.o *.extapps/picopass/*:*.o
                       *.extapps/passy/scenes/* *.extapps/picopass/scenes/*) .text.*)
        *(.stub)

        KEEP (*(.init))
        KEEP (*(.fini))
    }

    /*
     * NFC apps and plugins: library and scene code in sections of their own.
     * The loader allocates every section separately, so a plugin then needs a
     * few blocks of 5-15 KB instead of one 30+ KB block, which a fragmented
     * heap often cannot provide. Matched by path, so no other app is affected.
     */
    .text.nfc_poll : ALIGN(4) {
        *.extapps/nfc*:*poller*.o(.text .text.*)
    }
    .text.nfc_listen : ALIGN(4) {
        *.extapps/nfc*:*listener*.o(.text .text.*)
    }
    .text.nfc_lib : ALIGN(4) {
        *.extapps/nfc*:*.o(.text .text.*)
    }
    .text.nfc_scene : ALIGN(4) {
        *.extapps/nfc*/*nfc_scene_*.o(.text .text.*)
    }

    /* Keep the RFID codecs and worker in separate heap allocations. */
    .text.lfrfid_protocols : ALIGN(4) {
        *liblfrfid.a:protocol_*.o(.text .text.*)
    }
    .text.lfrfid_lib : ALIGN(4) {
        *liblfrfid.a:*.o(.text .text.*)
    }

    /* Load the vendored NFC libraries and scenes independently of the app entry point. */
    .text.nfc_vendor_asn1 : ALIGN(4) {
        *.extapps/passy/asn1:*.o(.text .text.*)
        *.extapps/picopass/asn1:*.o(.text .text.*)
    }
    .text.nfc_vendor_lib : ALIGN(4) {
        *.extapps/passy/*:*.o(.text .text.*)
        *.extapps/picopass/*:*.o(.text .text.*)
    }
    .text.nfc_vendor_scenes : ALIGN(4) {
        *.extapps/passy/scenes/*.o(.text .text.*)
        *.extapps/picopass/scenes/*.o(.text .text.*)
    }

    .rodata : {
        *(.rodata)
        *(.rodata1)
        *(.rodata.*)
    }

    .data : {
        *(.data)
        *(.data1)
        *(.data.*)
    }


    .bss : {
        *(.bss)
        *(.bss*)
        *(.sbss)
        *(.sbss*)
        *(COMMON)
    }

    /* Default debug-related rules from ld */

    /* Stabs debugging sections.  */
    .stab          0 : { *(.stab) }
    .stabstr       0 : { *(.stabstr) }
    .stab.excl     0 : { *(.stab.excl) }
    .stab.exclstr  0 : { *(.stab.exclstr) }
    .stab.index    0 : { *(.stab.index) }
    .stab.indexstr 0 : { *(.stab.indexstr) }
    .gnu.build.attributes : { *(.gnu.build.attributes .gnu.build.attributes.*) }
    /* DWARF debug sections.
        Symbols in the DWARF debugging sections are relative to the beginning
        of the section so we begin them at 0.  */
    /* DWARF 1.  */
    .debug          0 : { *(.debug) }
    .line           0 : { *(.line) }
    /* GNU DWARF 1 extensions.  */
    .debug_srcinfo  0 : { *(.debug_srcinfo) }
    .debug_sfnames  0 : { *(.debug_sfnames) }
    /* DWARF 1.1 and DWARF 2.  */
    .debug_aranges  0 : { *(.debug_aranges) }
    .debug_pubnames 0 : { *(.debug_pubnames) }
    /* DWARF 2.  */
    .debug_info     0 : { *(.debug_info .gnu.linkonce.wi.*) }
    .debug_abbrev   0 : { *(.debug_abbrev) }
    .debug_line     0 : { *(.debug_line .debug_line.* .debug_line_end) }
    .debug_frame    0 : { *(.debug_frame) }
    .debug_str      0 : { *(.debug_str) }
    .debug_loc      0 : { *(.debug_loc) }
    .debug_macinfo  0 : { *(.debug_macinfo) }
    /* SGI/MIPS DWARF 2 extensions.  */
    .debug_weaknames 0 : { *(.debug_weaknames) }
    .debug_funcnames 0 : { *(.debug_funcnames) }
    .debug_typenames 0 : { *(.debug_typenames) }
    .debug_varnames  0 : { *(.debug_varnames) }
    /* DWARF 3.  */
    .debug_pubtypes 0 : { *(.debug_pubtypes) }
    .debug_ranges   0 : { *(.debug_ranges) }
    /* DWARF 5.  */
    .debug_addr     0 : { *(.debug_addr) }
    .debug_line_str 0 : { *(.debug_line_str) }
    .debug_loclists 0 : { *(.debug_loclists) }
    .debug_macro    0 : { *(.debug_macro) }
    .debug_names    0 : { *(.debug_names) }
    .debug_rnglists 0 : { *(.debug_rnglists) }
    .debug_str_offsets 0 : { *(.debug_str_offsets) }
    .debug_sup      0 : { *(.debug_sup) }
    .ARM.attributes 0 : { KEEP (*(.ARM.attributes)) KEEP (*(.gnu.attributes)) }
    .note.gnu.arm.ident 0 : { KEEP (*(.note.gnu.arm.ident)) }
    /DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) }

    /DISCARD/ : {
        *(.comment)
        *(.comment.*)
        *(.llvmbc)
        *(.llvmcmd)
    }
}
