import unittest
from calibration import recovery_evidence

class RecoveryTests(unittest.TestCase):
    def test_recovery_in_silence(self):
        r=recovery_evidence("PCM_GAP 256 3840 0 2\nPCM_RECOVERY gaps=1 skipped_frames=3584 unsafe=0\n")
        self.assertTrue(r["qualified"])
        self.assertEqual(r["skipped_frames"],3584)
    def test_recovery_near_marker(self):
        self.assertFalse(recovery_evidence("PCM_GAP 256 3840 1 2\nPCM_RECOVERY gaps=1 skipped_frames=3584 unsafe=1\n")["qualified"])
    def test_inconsistent_or_missing_summary(self):
        for log in ("PCM_GAP 256 3840 0 2\n", "PCM_GAP 256 3840 0 2\nPCM_RECOVERY gaps=0 skipped_frames=0 unsafe=0\n", "PCM_RECOVERY gaps=1 skipped_frames=3584 unsafe=0\n"):
            self.assertFalse(recovery_evidence(log)["qualified"])
    def test_legacy_logs(self):
        self.assertTrue(recovery_evidence("")["qualified"])
        self.assertFalse(recovery_evidence("")["reported"])

    def test_retry_only_valid_contaminated_recovery(self):
        from calibration import retryable_recovery
        self.assertTrue(retryable_recovery("PCM_GAP 256 3840 1 2\nPCM_RECOVERY gaps=1 skipped_frames=3584 unsafe=1\n"))
        self.assertFalse(retryable_recovery("PCM_GAP 256 3840 0 2\nPCM_RECOVERY gaps=1 skipped_frames=3584 unsafe=0\n"))
        self.assertFalse(retryable_recovery("PCM_GAP 256 3840 1 2\n"))
        self.assertFalse(retryable_recovery("PCM_GAP 256 3840 1 2\nPCM_RECOVERY gaps=1 skipped_frames=3584 unsafe=1\nPaced PCM failure: reason=2"))
