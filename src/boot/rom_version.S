/*
 * Version banner.
 *
 * The link script pins this to 0xBFC7FF32, where the retail v4.x ROMs keep
 * theirs. Emulators and identification tools look for a version string at that
 * offset, so matching the placement keeps our image recognisable to them.
 */

    .section .romversion, "a", @progbits
    .asciz "System ROM Version 0.1 PS1BiosRebuild"
