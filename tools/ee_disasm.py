"""Disassembles a function or a range of the game ELF with capstone. The tool itself is PS2Recomp/tools/ee_disasm.py (patches/0126); this wrapper only fills in this game's names:
    the function map also reads the names of config/recomp.toml (--config)
"""
import os
import runpy
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(REPO, 'PS2Recomp', 'tools', 'ee_disasm.py')


def build_argv(argv):
    """The arguments the tool gets: the caller's, with this game's defaults added."""
    argv = list(argv)
    if '--config' not in argv:
        argv += ['--config', os.path.join(REPO, 'config', 'recomp.toml')]
    return argv


if __name__ == '__main__':
    if not os.path.exists(TOOL):
        sys.exit('PS2Recomp/tools/ee_disasm.py is made by patches/0126: run scripts\\build.cmd (or scripts/linux-tests.sh) once')
    sys.argv = [TOOL] + build_argv(sys.argv[1:])
    runpy.run_path(TOOL, run_name='__main__')
