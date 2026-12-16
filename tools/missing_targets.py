"""Lists the direct calls and jumps (and with --data-pointers the function pointers) whose target has no generated function (run after a build). The tool itself is ps2x-toolkit/tools/missing_targets.py; this wrapper only fills in this game's names:
    the ELF defaults to game/SLES_535.24; the entry points of --entry-points are named mksm_ptr_<address> (config/recomp.toml)
"""
import os
import runpy
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(REPO, 'ps2x-toolkit', 'tools', 'missing_targets.py')


def build_argv(argv):
    """The arguments the tool gets: the caller's, with this game's defaults added."""
    argv = list(argv)
    positional = [a for i, a in enumerate(argv) if not a.startswith('--') and (i == 0 or argv[i - 1] not in ('--runner', '--prefix'))]
    if not positional:
        argv.insert(0, os.path.join(REPO, 'game', 'SLES_535.24'))
    if '--prefix' not in argv:
        argv += ['--prefix', 'mksm_ptr_']
    return argv


if __name__ == '__main__':
    if not os.path.exists(TOOL):
        sys.exit('ps2x-toolkit/tools/missing_targets.py comes with the ps2x-toolkit submodule: run git submodule update --init ps2x-toolkit')
    sys.argv = [TOOL] + build_argv(sys.argv[1:])
    runpy.run_path(TOOL, run_name='__main__')
