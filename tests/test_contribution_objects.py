"""The shipped-code check finds each game's objects however CMake mirrors their sources."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_contribution


class GameObjectTests(unittest.TestCase):
    def objects(self, mirrored):
        with tempfile.TemporaryDirectory() as folder:
            build = Path(folder)
            directory = build / "CMakeFiles" / "cube_game.dir"
            obj = directory / mirrored
            obj.parent.mkdir(parents=True)
            obj.write_bytes(b"")
            (build / "libcube_game.a").write_bytes(b"")
            return {game: len(found) for game, found in check_contribution.game_objects(build).items()}

    def test_a_source_below_the_source_directory(self):
        self.assertEqual(self.objects("games/cube/src/cube.cpp.o"), {"cube": 1})

    def test_a_source_mirrored_by_its_absolute_path(self):
        # A build whose source directory is a link to the checkout: the
        # checkout's own path (here .../games/games) is not a game.
        checkout = Path("/home/runner/work/games/games")
        mirrored = Path(*checkout.parts[1:]) / "games" / "cube" / "src" / "cube.cpp.o"
        with patch.object(check_contribution, "ROOT", checkout), patch.dict(os.environ, {"GAMES_ROOT": ""}):
            self.assertEqual(self.objects(mirrored), {"cube": 1})

    def test_a_shared_source_is_no_game(self):
        self.assertEqual(self.objects("src/game_text.cpp.o"), {})


if __name__ == "__main__":
    unittest.main()
