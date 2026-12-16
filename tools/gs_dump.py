"""Lists what a GS dump (MKSM_GS_DUMP, src/trace_gs_dump.cpp) draws. The tool itself is ps2x-toolkit/tools/gs_dump.py; this wrapper only fills in this game's names:
    the dump's magic is MKGD, the tool's default
"""
import os
import runpy
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(REPO, 'ps2x-toolkit', 'tools', 'gs_dump.py')


def build_argv(argv):
    """The arguments the tool gets: the caller's, with this game's defaults added."""
    argv = list(argv)
    pass
    return argv


if __name__ == '__main__':
    if not os.path.exists(TOOL):
        sys.exit('ps2x-toolkit/tools/gs_dump.py comes with the ps2x-toolkit submodule: run git submodule update --init ps2x-toolkit')
    sys.argv = [TOOL] + build_argv(sys.argv[1:])
    runpy.run_path(TOOL, run_name='__main__')
