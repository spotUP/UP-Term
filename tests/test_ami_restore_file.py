#!/usr/bin/env python3
"""ami.restore_file puts a prefs file back although wasabid cannot rename over it ("rename into place failed"): it deletes
the old file and puts again. Any other failed put is passed on, with nothing deleted."""
import pathlib, sys, unittest
from unittest import mock
ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/rig'))
import ami


class RestoreFile(unittest.TestCase):
    def restore(self, *answers):
        sent, puts = [], mock.Mock(side_effect=answers)
        with mock.patch.object(ami, 'req', lambda t, b, **k: sent.append(b[2:].decode('latin-1'))), mock.patch.object(ami, 'put', puts):
            try: ami.restore_file('ENV:Patina/prefs', b'x')
            finally: self.deletes, self.puts = [s for s in sent if s.startswith('Delete')], puts.call_count

    def test_deletes_and_puts_again(self):
        self.restore(SystemExit('ERR: rename into place failed'), None)
        self.assertEqual((len(self.deletes), self.puts), (1, 2))

    def test_other_errors_delete_nothing(self):
        with self.assertRaises(SystemExit):
            self.restore(SystemExit('ERR: write failed - disk full?'))
        self.assertEqual((self.deletes, self.puts), ([], 1))

    def test_plain_put(self):
        self.restore(None)
        self.assertEqual((self.deletes, self.puts), ([], 1))


if __name__ == '__main__':
    unittest.main()
