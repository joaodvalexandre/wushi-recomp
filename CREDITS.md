# Credits

Wu Shi Recomp (`wushi-recomp`), the PS2 static recompilation of MKSM (PAL `SLES-53524`) for Windows, is built on the
work of these people and projects. Thank you.

- [ran-j](https://github.com/ran-j) and the contributors of [PS2Recomp](https://github.com/ran-j/PS2Recomp), the
  recompiler and runtime the project's toolkit, ps2x-toolkit, is derived from.
- [ermaccer](https://github.com/ermaccer), for [MKSMHook](https://github.com/ermaccer/MKSMHook). The way into the
  game's own debug menu (rewriting the pause menu's Continue entry) comes from it; the PAL addresses were worked out
  from its US ones, and `MKSM_DEBUG_MENU=1` uses that menu's Map Select to test the game room by room. The port's hook
  menu (free camera, game modes, enemy spawner, freeze, any character on the character select) is our own code for
  the PAL release, written from MKSMHook's behaviour; MKSMHook itself (its source or its ELF) is not used or
  distributed.
- [OAleex](https://github.com/OAleex), for inspiration and for insights on game-specific edge cases.
- [Julio Cacko](https://juliocacko.itch.io/free-input-prompts), for the Input Prompts icons (CC0 1.0): the button
  prompts the game shows for a PlayStation or Xbox controller and for the keyboard, in `assets/prompts` (used until
  our own replacement is ready).
- [Richard Geldreich](https://github.com/richgel999), for bc7enc from
  [bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo) (MIT or public domain, in `launcher/third_party/bc7enc` with
  its licence): the launcher compresses the HD pack's pictures to BC7 with it.
- An HD texture pack (2886 textures at 4x), used for testing purposes only; it is not part of this repository.

Wu Shi Recomp is licensed under the GPL, see [LICENSE](LICENSE); ps2x-toolkit has its own license (GPLv3) in the submodule.
