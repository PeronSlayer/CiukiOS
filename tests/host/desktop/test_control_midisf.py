"""SoundFont confirmation through the real panel and toolkit."""
import unittest
from . import test_control_completion as completion


class MidiSoundFontPanel(unittest.TestCase):
    def test_confirmation(self):
        completion.ControlCompletionTests().harness('midisf-confirm', 'tests/host/desktop/control_midisf_test.c')


if __name__ == '__main__':
    unittest.main()
