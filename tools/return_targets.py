"""Lists the calls whose return address the generated code cannot resume at (run after a build). The tool itself is ps2x-toolkit/tools/return_targets.py; this wrapper only fills in this game's names:
    the runner folder defaults to ps2x-toolkit/ps2xRuntime/src/runner
"""
import os
import runpy
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(REPO, 'ps2x-toolkit', 'tools', 'return_targets.py')


def build_argv(argv):
    """The arguments the tool gets: the caller's, with this game's defaults added."""
    argv = list(argv)
    if not argv:
        argv.append(os.path.join(REPO, 'ps2x-toolkit', 'ps2xRuntime', 'src', 'runner'))
    return argv


if __name__ == '__main__':
    if not os.path.exists(TOOL):
        sys.exit('ps2x-toolkit/tools/return_targets.py comes with the ps2x-toolkit submodule: run git submodule update --init ps2x-toolkit')
    sys.argv = [TOOL] + build_argv(sys.argv[1:])
    runpy.run_path(TOOL, run_name='__main__')
