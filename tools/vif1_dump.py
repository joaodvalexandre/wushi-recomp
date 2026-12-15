"""Lists the VIF1 commands of a recording of VIF1 data (an MKVD file). The tool itself is PS2Recomp/tools/vif1_dump.py (patches/0126); this wrapper only fills in this game's names:
    the recording's magic is MKVD, the tool's default
"""
import os
import runpy
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(REPO, 'PS2Recomp', 'tools', 'vif1_dump.py')


def build_argv(argv):
    """The arguments the tool gets: the caller's, with this game's defaults added."""
    argv = list(argv)
    pass
    return argv


if __name__ == '__main__':
    if not os.path.exists(TOOL):
        sys.exit('PS2Recomp/tools/vif1_dump.py is made by patches/0126: run scripts\\build.cmd (or scripts/linux-tests.sh) once')
    sys.argv = [TOOL] + build_argv(sys.argv[1:])
    runpy.run_path(TOOL, run_name='__main__')
