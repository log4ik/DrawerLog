"""Reject interrupted, short, unidentified, and incomplete long-run evidence."""
import importlib.util
from pathlib import Path
import unittest
import tempfile
import json

spec = importlib.util.spec_from_file_location('collector', Path(__file__).parents[1]/'tools/lab4_collect.py')
module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module)


class CollectorEvidenceTests(unittest.TestCase):
    def complete(self):
        item = module.Evidence(); item.line('DrawerLog lab4 build=example')
        for ms in range(1000, 3602000, 1000): item.line(f'STATE ms={ms}')
        item.line('EVENT seq=1'); item.line('JOURNAL begin'); item.line('JOURNAL end')
        return item

    def test_one_continuous_hour(self):
        self.assertTrue(self.complete().result(3600000, 1)['valid'])

    def test_short_host_hour_is_insufficient(self):
        item = self.complete(); item.times = item.times[:500]
        self.assertIn('insufficient_mcu_interval', item.result(3600000, 1)['validation_errors'])

    def test_reset_cannot_concatenate_two_runs(self):
        item = self.complete(); item.times.insert(1801, 0)
        self.assertIn('clock_discontinuity_or_missing_heartbeat', item.result(3600000, 1)['validation_errors'])

    def test_missing_heartbeat_and_second_boot(self):
        item = self.complete(); item.times.pop(100); item.line('DrawerLog lab4 build=example')
        self.assertFalse(item.result(3600000, 1)['valid'])

    def test_dump_must_finish(self):
        item = self.complete(); item.line('JOURNAL begin')
        self.assertIn('incomplete_dump', item.result(3600000, 1)['validation_errors'])

    def test_product_failure_is_retained_as_measurement(self):
        item = self.complete(); item.line('HEALTH rx_lost=10 archive_error=1')
        result = item.result(3600000, 1)
        self.assertTrue(result['valid']); self.assertEqual(result['counters_max']['archive_error'], 1)

    def test_wrong_stand_cannot_supply_an_hour_for_another_elf(self):
        item = self.complete(); item.expected_banner = 'DrawerLog lab4 build=other'
        self.assertIn('running_firmware_banner_mismatch', item.result(3600000, 1)['validation_errors'])

    def test_unsigned_backward_timer_jump_is_not_valid_evidence(self):
        item = self.complete(); item.line('STAT name=loop max_us=4294903252')
        self.assertIn('impossible_internal_timing_duration', item.result(3600000, 1)['validation_errors'])

    def test_unregistered_custom_stimulus_is_rejected_before_collection(self):
        with tempfile.TemporaryDirectory() as folder:
            stand = Path(folder)
            (stand/'diagram.json').write_text(json.dumps({'parts':[{'type':'chip-stim'}]}))
            (stand/'wokwi.toml').write_text('[wokwi]\nversion=1\n')
            with self.assertRaisesRegex(ValueError, 'missing .*registration'):
                module.stand_input_hashes(stand)

    def test_registered_stimulus_retains_actual_binary_and_source_hashes(self):
        with tempfile.TemporaryDirectory() as folder:
            stand = Path(folder)
            (stand/'diagram.json').write_text(json.dumps({'parts':[{'type':'chip-stim'}]}))
            (stand/'wokwi.toml').write_text("[wokwi]\nversion=1\n[[chip]]\nname='stim'\nbinary='stim.chip.wasm'\n")
            (stand/'stim.chip.wasm').write_bytes(b'\x00asm\x01\x00\x00\x00')
            (stand/'stim.chip.json').write_text('{"pins":[]}')
            (stand/'stim.chip.c').write_text('void chip_init(void) {}')
            hashes = module.stand_input_hashes(stand)
            self.assertIn('stim.chip.wasm', hashes)
            self.assertIn('stim.chip.c', hashes)


if __name__ == '__main__': unittest.main()
