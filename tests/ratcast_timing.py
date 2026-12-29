"""Match explicit audiovisual markers on the same host clock."""
import sys
from pathlib import Path

def parse(sender, receiver):
    tx, mix, decoded, rx = {}, {}, {}, {}
    for line in sender.splitlines():
        parts = line.split()
        if not parts:
            continue
        if parts[0] == "RATCAST_MARK_TX":
            tx[int(parts[1])] = int(parts[2])
        elif parts[0] == "RATCAST_MARK_SENDER_MIX":
            mix[int(parts[1])] = tuple(map(int, parts[2:]))
    for line in receiver.splitlines():
        parts = line.split()
        if "RATCAST_STAGE_DECODE" in parts:
            i = parts.index("RATCAST_STAGE_DECODE")
            kind, ident, ts, observed = parts[i+1:]
            decoded.setdefault(int(ident), {})[kind] = (int(ts), int(observed))
        elif parts and parts[0] == "RATCAST_MARK_RX":
            rx[int(parts[1])] = tuple(map(int, parts[2:]))
    pairs = []
    for ident in sorted(tx.keys() & mix.keys() & decoded.keys() & rx.keys()):
        if ident < 3 or set(decoded[ident]) != {"V", "A"}:
            continue
        v, a, vo, ao = rx[ident]
        mv, ma, mvo, mao = mix[ident]
        dv, dvo = decoded[ident]["V"]
        da, dao = decoded[ident]["A"]
        pairs.append((ident, (ma-mv)/1e6, (da-dv)/1e6, (a-v)/1e6,
                      (v-dv)/1e6, (a-da)/1e6,
                      (vo-tx[ident])/1e6, (ao-tx[ident])/1e6,
                      (dvo-dv)/1e6, (dao-da)/1e6))
    return pairs

if __name__ == "__main__":
    pairs = parse(Path(sys.argv[1]).read_text(), Path(sys.argv[2]).read_text())
    for ident, mix, dec, skew, vshift, ashift, vl, al, vlate, alate in pairs:
        print(f"RATCAST_TIMING id={ident} sender_mix_ms={mix:.2f} decoded_ms={dec:.2f} "
              f"audio_minus_video_ms={skew:.2f} video_shift_ms={vshift:.2f} audio_shift_ms={ashift:.2f} "
              f"video_observed_ms={vl:.2f} audio_observed_ms={al:.2f} "
              f"video_decode_late_ms={vlate:.2f} audio_decode_late_ms={alate:.2f}")
    assert len(pairs) >= 4, f"Only {len(pairs)} matched stage markers"
    if "--require-skew-budget" in sys.argv:
        assert max(abs(row[3]-row[2]) for row in pairs) <= 60, "Receiver output changed decoded A/V skew by >60 ms"
