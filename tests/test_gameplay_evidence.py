import unittest
from gameplay_evidence import qualify

class GameplayTests(unittest.TestCase):
    def test_complete_replay(self):
        t=100000000000
        game="PROBE_MAP_IMPORTED\nPROBE_REPLAY_IMPORTED\nPROBE_PLAYER_ENTER "+str(t)+"\n"
        game+="".join(f"PROBE_JUDGEMENT {i+1} {3000+i*1000} {3000+i*1000} Great 1 {t+(3+i)*10**9}\n" for i in range(20))
        game+=f"PROBE_PLAYER_RESULTS 1 0 {t+24*10**9}\nentered SoloResultsScreen#123\n"
        audio="".join(f"GAME_EFFECT {t+(3+i)*10**9+20000000}\n" for i in range(20))
        r=qualify(game,audio)
        self.assertTrue(r["passed"])
        self.assertEqual(r["matched_hitsounds"],20)
        self.assertAlmostEqual(r["judgement_to_audio_median_ms"],20)
        self.assertFalse(qualify(game,audio.splitlines()[0])["passed"])
        self.assertFalse(qualify(game.replace("Great 1","Miss 0",1),audio)["passed"])
        self.assertFalse(qualify(game.replace("entered SoloResultsScreen","waiting on SoloResultsScreen"),audio)["passed"])
        self.assertFalse(qualify(game,audio+f"GAME_EFFECT {t+3100000000}\n")["passed"])

    def test_ruleset_identity(self):
        t=100000000000
        game=f"PROBE_MAP_IMPORTED\nPROBE_REPLAY_IMPORTED\nPROBE_MODE 3\nPROBE_PLAYER_ENTER {t}\n"
        game+="".join(f"PROBE_JUDGEMENT {i+1} {3000+i*1000} {3000+i*1000} Perfect 1 {t+(3+i)*10**9}\n" for i in range(20))
        game+=f"PROBE_PLAYER_RESULTS 1 0 {t+24*10**9}\nentered SoloResultsScreen#123\n"
        audio="".join(f"GAME_EFFECT {t+(3+i)*10**9+20000000}\n" for i in range(20))
        self.assertTrue(qualify(game,audio,mode=3)["passed"])
        self.assertFalse(qualify(game,audio,mode=1)["passed"])
        self.assertFalse(qualify(game.replace("PROBE_MODE 3\n",""),audio,mode=3)["passed"])
        self.assertFalse(qualify(game+"PROBE_MODE 3\n",audio,mode=3)["passed"])

    def test_capture_off_has_no_audio_claim(self):
        t=100000000000
        game=f"PROBE_MAP_IMPORTED\nPROBE_REPLAY_IMPORTED\nPROBE_MODE 2\nPROBE_PLAYER_ENTER {t}\n"
        game+="".join(f"PROBE_JUDGEMENT {i+1} {3000+i*1000} {3000+i*1000} Great 1 {t+(3+i)*10**9}\n" for i in range(20))
        game+=f"PROBE_PLAYER_RESULTS 1 0 {t+24*10**9}\nentered SoloResultsScreen#123\n"
        r=qualify(game,"",mode=2,capture=False)
        self.assertTrue(r["passed"])
        self.assertIsNone(r["matched_hitsounds"])
        self.assertFalse(qualify(game,"",mode=2)["passed"])
        self.assertFalse(qualify(game,"GAME_EFFECT 123\n",mode=2,capture=False)["passed"])

    def test_dense_chord_groups(self):
        from gameplay_patterns import hit_groups
        t=100000000000
        groups=hit_groups(3,"dense")
        game=f"PROBE_MAP_IMPORTED\nPROBE_REPLAY_IMPORTED\nPROBE_MODE 3\nPROBE_PLAYER_ENTER {t}\n"
        i=0
        for ms,positions in groups:
            for _ in positions:
                i+=1
                game+=f"PROBE_JUDGEMENT {i} {ms} {ms} Perfect 1 {t+ms*1000000+i}\n"
        game+=f"PROBE_PLAYER_RESULTS 1 0 {t+24000000000}\nentered SoloResultsScreen#123\n"
        audio="".join(f"GAME_EFFECT {t+ms*1000000+20000000}\n" for ms,_ in groups)
        r=qualify(game,audio,mode=3,pattern="dense")
        self.assertTrue(r["passed"],r)
        self.assertEqual(r["actual_judgements"],80)
        self.assertEqual(r["matched_effect_groups"],64)
        self.assertIsNone(r["matched_hitsounds"])
        self.assertFalse(qualify(game,audio.splitlines()[0],mode=3,pattern="dense")["passed"])
        self.assertFalse(qualify(game,audio+audio.splitlines()[0]+"\n",mode=3,pattern="dense")["passed"])
        self.assertFalse(qualify(game.replace("Perfect 1","Miss 0",1),audio,mode=3,pattern="dense")["passed"])
        self.assertFalse(qualify(game,audio,mode=3)["passed"])

    def test_dense_sequence_does_not_waive_timing_gate(self):
        from gameplay_patterns import hit_groups
        t=100000000000
        groups=hit_groups(0,"dense")
        game=f"PROBE_MAP_IMPORTED\nPROBE_REPLAY_IMPORTED\nPROBE_MODE 0\nPROBE_PLAYER_ENTER {t}\n"
        game+="".join(f"PROBE_JUDGEMENT {i+1} {ms} {ms} Great 1 {t+ms*1000000}\n" for i,(ms,_) in enumerate(groups))
        game+=f"PROBE_PLAYER_RESULTS 1 0 {t+24000000000}\nentered SoloResultsScreen#123\n"
        audio="".join(f"GAME_EFFECT {t+ms*1000000+83000000}\n" for ms,_ in groups)
        r=qualify(game,audio,mode=0,pattern="dense")
        self.assertFalse(r["passed"])
        self.assertTrue(r["sequence_alignment"]["qualified"])
        self.assertEqual(r["sequence_alignment"]["matched"],64)
        self.assertEqual(r["sequence_alignment"]["original_window_violations"],64)
        self.assertFalse(qualify(game.replace("Great 1","Miss 0",1),audio,mode=0,pattern="dense")["sequence_alignment"]["qualified"])
