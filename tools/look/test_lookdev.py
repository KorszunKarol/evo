"""Protocol and metric regressions; run with python3 -m unittest discover -s tools/look."""
import contextlib
import io
import json
from pathlib import Path
import subprocess
import struct
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

import numpy as np
from PIL import Image

import bench
import lookdev
import metrics


class LookdevTests(unittest.TestCase):
    def test_cropped_metrics_match_reference_at_edges_and_nearby_creatures(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            beauty, mask = root / 'beauty.png', root / 'mask.png'
            rng = np.random.default_rng(713)
            pixels = rng.integers(0, 256, (128, 192, 3), dtype=np.uint8)
            labels = np.zeros_like(pixels)
            for y, x, h, w in [(0, 0, 10, 12), (115, 180, 13, 12), (40, 60, 20, 10), (40, 73, 20, 10), (90, 90, 2, 2)]:
                labels[y:y+h, x:x+w] = 255
            Image.fromarray(pixels).save(beauty)
            Image.fromarray(labels).save(mask)
            cell, contrasts = lookdev.analyse_cell((str(beauty), str(mask)))
            self.assertEqual(contrasts, bench.creature_contrasts(beauty, mask))
            self.assertEqual(cell['value'], metrics.value_structure(beauty))
            self.assertEqual(cell['readability']['n'], 4)

    def test_raw_transport_preserves_pixels_and_rejects_truncation(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'frame.rgb'
            pixels = np.random.default_rng(14).integers(0, 256, (48, 64, 3), dtype=np.uint8)
            path.write_bytes(struct.pack('<II', 64, 48) + pixels.tobytes())
            lookdev.encode_frame(path)
            with Image.open(path.with_suffix('.png')) as image:
                np.testing.assert_array_equal(np.asarray(image), pixels)
            self.assertFalse(path.exists())
            path.write_bytes(struct.pack('<II', 64, 48) + b'x')
            with self.assertRaises(ValueError):
                lookdev.encode_frame(path)

    def test_atomic_request_and_complete_output_transfer(self):
        with tempfile.TemporaryDirectory() as directory, patch.object(lookdev, 'BASE', Path(directory)):
            server = lookdev.Server('compat')
            (server.queue / 'requests').mkdir()
            errors = []

            def respond():
                try:
                    deadline = time.monotonic() + 3
                    while time.monotonic() < deadline:
                        requests = list((server.queue / 'requests').glob('*.json'))
                        if requests:
                            request = json.loads(requests[0].read_text())
                            output = server.queue / 'out' / request['id']
                            output.mkdir(parents=True)
                            (output / 'timings.json').write_text('{"renderer":"test"}')
                            lookdev.write_json(output / 'done.json', {'status': 'ok', 'errors': []})
                            return
                        time.sleep(.005)
                    raise TimeoutError('no request arrived')
                except Exception as error:
                    errors.append(error)

            worker = threading.Thread(target=respond)
            worker.start()
            destination = Path(directory) / 'capture'
            done = server.request({'type': 'render'}, destination, 4)
            worker.join()
            self.assertEqual(errors, [])
            self.assertEqual(done['status'], 'ok')
            self.assertEqual(json.loads((destination / 'timings.json').read_text())['renderer'], 'test')
            self.assertEqual(list((server.queue / 'requests').glob('*.tmp')), [])
            self.assertEqual(list((server.queue / 'out').iterdir()), [])

    def test_failed_windows_sync_does_not_advance_source_manifest(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            with patch.object(lookdev, 'BASE', root / 'local'), patch.object(lookdev, 'STAGE', root / 'stage'):
                server = lookdev.Server('forward')
                with patch.object(lookdev.subprocess, 'run', side_effect=subprocess.CalledProcessError(1, 'rsync')):
                    with self.assertRaises(subprocess.CalledProcessError):
                        server.sync({'shader.gdshader': 'abc'})
                self.assertFalse(server.state_path.exists())

    def test_run_names_cannot_escape_output_root(self):
        for name in ('../outside', '/tmp/outside', 'a/b', '..\\outside'):
            with self.subTest(name=name), contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as raised:
                    lookdev.main(['render', name, '--tier', 'compat'])
                self.assertEqual(raised.exception.code, 2)


if __name__ == '__main__':
    unittest.main()
