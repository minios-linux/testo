#!/usr/bin/env python3
"""Check init-script dispatch without starting a service or loading modules."""
import os
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPTS = [ROOT / "src/testo_guest_additions/pkg/linux" / ("init.d." + backend)
           for backend in ("QEMU", "HYPERV")]

class InitDispatchTests(unittest.TestCase):
    def run_script(self, script, args, fail="", code="0"):
        with tempfile.TemporaryDirectory(prefix="ga-init-test-") as directory:
            root = pathlib.Path(directory)
            log = root / "calls"
            fake = root / "testo-guest-additions"
            fake.write_text("#!/bin/bash\nprintf '<%s>' \"$@\" >>\"$TEST_CALLS\"\nprintf '\\n' >>\"$TEST_CALLS\"\n"
                            "if [ \"${1:-}\" = \"$TEST_FAIL\" ]; then exit \"$TEST_CODE\"; fi\n")
            fake.chmod(0o755)
            modprobe = root / "modprobe"
            modprobe.write_text("#!/bin/sh\nexit 0\n")
            modprobe.chmod(0o755)
            env = dict(os.environ, PATH=str(root) + ":" + os.environ["PATH"],
                       TEST_CALLS=str(log), TEST_FAIL=fail, TEST_CODE=code)
            result = subprocess.run(["bash", str(script), *args], env=env,
                                    capture_output=True, text=True, timeout=5)
            return result.returncode, log.read_text().splitlines()

    def test_restart_stops_then_starts(self):
        for script in SCRIPTS:
            with self.subTest(script=script.name):
                self.assertEqual(self.run_script(script, ["restart"]),
                                 (0, ["<stop>", "<start>"]))

    def test_force_reload_preserves_argument_boundaries(self):
        for script in SCRIPTS:
            with self.subTest(script=script.name):
                self.assertEqual(self.run_script(script, ["force-reload", "--foreground", "two words"]),
                                 (0, ["<stop>", "<start><--foreground><two words>"]))

    def test_failed_stop_does_not_start_another_instance(self):
        for script in SCRIPTS:
            with self.subTest(script=script.name):
                self.assertEqual(self.run_script(script, ["restart"], "stop", "42"),
                                 (42, ["<stop>"]))

    def test_restart_propagates_start_failure(self):
        for script in SCRIPTS:
            with self.subTest(script=script.name):
                self.assertEqual(self.run_script(script, ["restart"], "start", "17"),
                                 (17, ["<stop>", "<start>"]))

    def test_status_keeps_the_existing_binary_exit_convention(self):
        for script in SCRIPTS:
            with self.subTest(script=script.name):
                self.assertEqual(self.run_script(script, ["status"], "status", "1"),
                                 (1, ["<status>"]))

if __name__ == "__main__":
    unittest.main()
