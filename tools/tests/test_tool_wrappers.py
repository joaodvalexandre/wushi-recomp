"""The wrappers in tools/ (missing_targets, return_targets, ee_disasm, gs_dump, vif1_dump) only add this game's names
to ps2x-toolkit/tools. Run: python3 -I -m unittest discover -s tools/tests"""
import importlib.util
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")


def load(name):
    spec = importlib.util.spec_from_file_location("wrapper_" + name, os.path.join(ROOT, "tools", name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class WrapperArguments(unittest.TestCase):
    def test_missing_targets_defaults_to_this_games_elf_and_entry_point_names(self):
        argv = load("missing_targets").build_argv([])
        self.assertTrue(argv[0].replace("\\", "/").endswith("game/SLES_535.24"))
        self.assertEqual(argv[-2:], ["--prefix", "mksm_ptr_"])

    def test_missing_targets_keeps_what_the_caller_gave(self):
        argv = load("missing_targets").build_argv(["other.elf", "--data-pointers", "--prefix", "x_"])
        self.assertEqual(argv, ["other.elf", "--data-pointers", "--prefix", "x_"])
        argv = load("missing_targets").build_argv(["--runner", "folder"])  # an option's value is not the ELF
        self.assertTrue(argv[0].replace("\\", "/").endswith("game/SLES_535.24"))

    def test_return_targets_defaults_to_the_runner_folder(self):
        argv = load("return_targets").build_argv([])
        self.assertTrue(argv[0].replace("\\", "/").endswith("ps2x-toolkit/ps2xRuntime/src/runner"))
        self.assertEqual(load("return_targets").build_argv(["x"]), ["x"])

    def test_ee_disasm_reads_the_recompiler_configuration_of_the_game(self):
        argv = load("ee_disasm").build_argv(["game.elf", "0x100000"])
        self.assertEqual(argv[:2], ["game.elf", "0x100000"])
        self.assertTrue(argv[argv.index("--config") + 1].replace("\\", "/").endswith("config/recomp.toml"))
        self.assertEqual(load("ee_disasm").build_argv(["a", "b", "--config", "c.toml"]).count("--config"), 1)

    def test_the_dump_tools_pass_their_arguments_on(self):
        self.assertEqual(load("gs_dump").build_argv(["d", "--batches"]), ["d", "--batches"])
        self.assertEqual(load("vif1_dump").build_argv(["d", "--summary"]), ["d", "--summary"])

    def test_a_wrapper_runs_the_tool_in_the_patched_tree(self):
        if not os.path.exists(os.path.join(ROOT, "ps2x-toolkit", "tools", "return_targets.py")):
            self.skipTest("ps2x-toolkit/tools comes with the submodule (git submodule update --init ps2x-toolkit)")
        with tempfile.TemporaryDirectory() as folder:
            with open(os.path.join(folder, "sub_00100000.cpp"), "w") as handle:
                handle.write("// Address: 0x100000 - 0x100010\nSET_GPR_U32(ctx, 31, 0x100008u);\n")
            result = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "return_targets.py"), folder],
                                    capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("1 function(s), 0 unresumable return address(es)", result.stdout)


if __name__ == "__main__":
    unittest.main()
