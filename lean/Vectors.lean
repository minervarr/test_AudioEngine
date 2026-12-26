import AudioProofs
open AudioProofs

/-- First 64 states of DitherLCG (seed 0x12345678), as the 24-bit numerators `state >> 8`. -/
def main : IO Unit := do
  let mut s : BitVec 32 := 0x12345678
  for _ in [0:64] do
    s := step s
    IO.println s!"{(s >>> 8).toNat}"
