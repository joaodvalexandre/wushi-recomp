import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import subtitle_pack  # noqa: E402


class SubtitlePackTest(unittest.TestCase):
    def write(self, folder, name, text):
        path = os.path.join(folder, name)
        with open(path, "w", encoding="utf-8") as out:
            out.write(text)
        return path

    def test_build_maps_stems_to_ids_and_seconds(self):
        with tempfile.TemporaryDirectory() as folder:
            names = self.write(folder, "names.tsv",
                               "0x28\t0x0000abcd\tVO_A_AHX_VO_X_01_ADX\t1\t0\n"
                               "0x28\t0x00001234\tVO_B_AHX_VO_X_01_ADX\t2\t0\n"
                               "0x28\t0x00000001\tSND_FX_WHOOSH\t3\t1\n")
            index = self.write(folder, "index.tsv",
                               "vo_x_01\tc0\tA\t0x0\t1\t2.50\nvo_x_01\tc1\tA\t0x0\t1\t3.25\n")
            text = self.write(folder, "fr.tsv", "vo_x_01\t  Bonjour,   humain.\nvo_y_02\tPerdu.\n")
            lines, missing = subtitle_pack.build(names, index, text, "fr")
            self.assertIn("00001234 3.25 = Bonjour, humain.", lines)
            self.assertIn("0000ABCD 3.25 = Bonjour, humain.", lines)
            self.assertEqual(missing, [])
            # vo_y_02 has no definition: its name under the voice banks seen (VO_A, VO_B)
            self.assertIn(f"{subtitle_pack.sound_id('VO_A_AHX_VO_Y_02_ADX'):08X} 3.00 = Perdu.", lines)

    def test_sound_id_is_the_games_hash(self):
        self.assertEqual(subtitle_pack.sound_id("VO_FOUNDRY_AHX_VO_KUNGLAO_FOUND_5_01_ADX"), 0x67D43C24)


if __name__ == "__main__":
    unittest.main()
