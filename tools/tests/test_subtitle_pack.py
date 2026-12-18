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

    def test_cues_keep_their_times(self):
        with tempfile.TemporaryDirectory() as folder:
            names = self.write(folder, "names.tsv", "0x28\t0x00000010\tMAP_A_AHX_CS_VO_GORO001_01_ADX\t1\t0\n")
            index = self.write(folder, "index.tsv", "")
            text = self.write(folder, "en.tsv", "")
            cues = self.write(folder, "cs.tsv", "cs_vo_Goro001_01\t0.00\t2.40\tFollow me.\n"
                                                "cs_vo_Goro001_01\t2.40\t5.10\tAgh!\n"
                                                "cs_vo_Goro001_01\t5.10\t5.30\tNow.\n")
            lines, missing = subtitle_pack.build(names, index, text, "en", cues)
            self.assertIn("00000010 2.40 @0.00 = Follow me.", lines)
            self.assertIn("00000010 0.50 @5.10 = Now.", lines)
            self.assertFalse(any("Agh" in line for line in lines))
            self.assertEqual(missing, [])

    def test_sounds_get_no_subtitle(self):
        for text in ["Ugh!", "Ha ha ha!", "Grrrr, Grrrr, Grr.", "Muaaaaaah!", "Agh!", "Hmph.", "...", "Ahhh!", "nnnnnnnn", "Awww.", "Kung Lao: AAAAAAAH!", "\u30a6\u30eb\u30cf!"]:
            self.assertTrue(subtitle_pack.is_sound(text), text)
        for text in ["No!", "Die, human!", "Heads Up!", "Ha! You missed.", "Oh no.", "Raiden: Ha! You missed.", "It\u2019s over\u2026"]:
            self.assertFalse(subtitle_pack.is_sound(text), text)

    def test_sound_id_is_the_games_hash(self):
        self.assertEqual(subtitle_pack.sound_id("VO_FOUNDRY_AHX_VO_KUNGLAO_FOUND_5_01_ADX"), 0x67D43C24)


if __name__ == "__main__":
    unittest.main()
