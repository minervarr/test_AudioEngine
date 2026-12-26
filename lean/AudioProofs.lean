/-
  AudioProofs -- additions to doc-audio-engine/proofs (AeProofs: requantizer, ring buffer, USB, SBC).
  This file covers what those do not:
    * the LCG used by `ae::Requantizer::tpdf` and `DitherLCG::nextTPDF`, and its JUMP-AHEAD form
      (the basis of the optimisation: two steps = one multiply-add with precomputed constants);
    * the integer part of `floatToInt16Dither` (audio_convert.h): truncation toward zero, saturation;
    * the float constants of wire_scale.h (`kInt32MaxF` is the largest float below 2^31).
  PROVED: statements about this model. NOT PROVED: IEEE-754 behaviour of the real float code; that the
  C++ equals the model -- tests/audio_math_test.cpp compares the real code with the model's output.
-/
import Std.Tactic.BVDecide

namespace AudioProofs

/-! ## The linear congruential generator -/

def A : BitVec 32 := 1664525
def C : BitVec 32 := 1013904223

/-- One step, exactly `state = state * 1664525u + 1013904223u` (arithmetic modulo 2^32). -/
def step (s : BitVec 32) : BitVec 32 := A * s + C

/-- Constants of the two-step jump: A^2 and C*(A+1), both modulo 2^32. -/
def A2 : BitVec 32 := A * A
def C2 : BitVec 32 := A * C + C

/-- THE identity behind the optimisation: two steps equal one multiply-add. -/
theorem jump2 (s : BitVec 32) : step (step s) = A2 * s + C2 := by
  simp only [step, A2, C2]
  rw [BitVec.mul_add, ← BitVec.mul_assoc, BitVec.add_assoc]

/-- The numeric values of the constants the C++ would hold (so no one has to trust the names). -/
theorem A2_value : A2 = 389569705 := by decide
theorem C2_value : C2 = 1196435762 := by decide

/-- Uniform deviate numerator: `state >> 8` is a 24-bit integer, exactly representable in float/double. -/
theorem numerator_24bit (s : BitVec 32) : (s >>> 8).toNat < 2 ^ 24 := by
  have h := s.isLt
  simp [BitVec.toNat_ushiftRight, Nat.shiftRight_eq_div_pow]
  omega

/-- Period: the LCG is full period (Hull-Dobell: c odd, a-1 divisible by 4) -- so the dither never
    cycles within 2^32 samples. Hull-Dobell for modulus 2^32: c odd and a ≡ 1 (mod 4). -/
theorem hull_dobell : C.toNat % 2 = 1 ∧ A.toNat % 4 = 1 := by decide

/-! ## audio_convert.h: the integer part of floatToInt16Dither -/

/-- C++ `static_cast<int32_t>(scaled)`: truncation toward zero, on a value with 8 fractional bits (z/256). -/
def truncQ8 (z : Int) : Int := if 0 ≤ z then z / 256 else -((-z) / 256)

/-- Truncation is off by up to one whole step (nearest rounding is off by at most half a step). -/
theorem trunc_error_lt_one (z : Int) : -256 < z - 256 * truncQ8 z ∧ z - 256 * truncQ8 z < 256 := by
  unfold truncQ8; split <;> omega

/-- ... and it is biased toward zero: the error has the sign of z (never overshoots). -/
theorem trunc_toward_zero (z : Int) :
    (0 ≤ z → 0 ≤ z - 256 * truncQ8 z) ∧ (z < 0 → z - 256 * truncQ8 z ≤ 0) := by
  unfold truncQ8; split <;> omega

/-- Round to nearest (ties away), the same quantity, for comparison: error at most half a step. -/
def nearestQ8 (z : Int) : Int := if 0 ≤ z then (z + 128) / 256 else -((-z + 128) / 256)
theorem nearest_error_le_half (z : Int) : -128 ≤ z - 256 * nearestQ8 z ∧ z - 256 * nearestQ8 z ≤ 128 := by
  unfold nearestQ8; split <;> omega

/-- The saturation in the C++ (`if > 32767 ... else if < -32768`) always lands in int16 range. -/
def sat16 (q : Int) : Int := if q > 32767 then 32767 else if q < -32768 then -32768 else q
theorem sat16_range (q : Int) : -32768 ≤ sat16 q ∧ sat16 q ≤ 32767 := by unfold sat16; split <;> (try split) <;> omega
theorem sat16_id (q : Int) (h1 : -32768 ≤ q) (h2 : q ≤ 32767) : sat16 q = q := by unfold sat16; split <;> (try split) <;> omega

/-- Scale asymmetry: +1.0 maps to +32767 but -1.0 maps to -32767, so -32768 is reachable only through dither. -/
theorem scale_symmetric_about_zero : (32767 : Int) * 1 = - ((32767 : Int) * (-1)) := by decide

/-! ## wire_scale.h: float constants -/

/-- kInt32MaxF = 2147483520 = 128 * (2^24 - 1): a 24-bit mantissa with all bits set, exponent 7. -/
theorem kInt32MaxF_is_float : (2147483520 : Nat) = 128 * (2 ^ 24 - 1) := by decide
/-- The next float above it is 2^31, which is not an int32: so it is the largest float below 2^31. -/
theorem kInt32MaxF_is_largest : 2147483520 + 128 = 2 ^ 31 := by decide
/-- 2^31 - 1 is NOT representable in float (it needs 31 significant bits; a float has 24). -/
theorem int32max_needs_31_bits : (2 ^ 31 - 1 : Nat) = 2147483647 ∧ 2147483647 % 128 = 127 := by decide


/-! ## Jump-ahead to ANY sample (what lets a GPU thread generate its own dither)

  `iter n s` is n LCG steps. `iter_closed`: iter n s = pw n * s + C * geo n, with pw n = A^n and geo n = 1 + A + .. + A^(n-1)
  (all modulo 2^32). `pw_add`, `geo_add`, `iter_add` give the composition, `pw_double` and `geo_double` the doubling step of
  binary exponentiation: a thread that holds sample index i reaches its states in O(log i) multiplications, independently of
  every other thread, with the exact bits of the sequential generator. PROVED for the integer model; the float conversion that
  follows (24-bit numerators, exact in a double) is `numerator_24bit`. NOT PROVED: that the C++ or a shader equals this model;
  tests/audio_math_test.cpp checks the C++ binary-exponentiation jump against the real generator.
-/
def iter : Nat → BitVec 32 → BitVec 32
  | 0, s => s
  | n + 1, s => step (iter n s)
def pw : Nat → BitVec 32
  | 0 => 1
  | n + 1 => A * pw n
def geo : Nat → BitVec 32
  | 0 => 0
  | n + 1 => A * geo n + 1
theorem iter_closed (n : Nat) (s : BitVec 32) : iter n s = pw n * s + C * geo n := by
  induction n with
  | zero => simp [iter, pw, geo]
  | succ n ih => simp only [iter, step, pw, geo, ih]; grind
theorem pw_add (m n : Nat) : pw (m + n) = pw m * pw n := by
  induction n with
  | zero => simp [pw]
  | succ n ih => rw [← Nat.add_assoc]; simp only [pw, ih]; grind
theorem geo_succ' (m : Nat) : geo (m + 1) = geo m + pw m := by
  induction m with
  | zero => simp [geo, pw]
  | succ m ih => simp only [geo, pw] at ih ⊢; grind
theorem geo_add (m n : Nat) : geo (m + n) = geo m + pw m * geo n := by
  induction n with
  | zero => simp [geo]
  | succ n ih => rw [← Nat.add_assoc]; simp only [geo, ih]; have := geo_succ' m; simp only [geo, pw] at this; grind
theorem iter_add (m n : Nat) (s : BitVec 32) : iter (m + n) s = iter m (iter n s) := by
  induction m with
  | zero => simp [iter]
  | succ m ih => rw [Nat.succ_add]; simp only [iter, ih]
theorem pw_double (n : Nat) : pw (2 * n) = pw n * pw n := by rw [show 2 * n = n + n by omega, pw_add]
theorem geo_double (n : Nat) : geo (2 * n) = geo n * (1 + pw n) := by rw [show 2 * n = n + n by omega, geo_add]; grind
/-- the two states sample i of the dither consumes (0-based, seed s) in closed form, independent of every other sample -/
theorem sample_states (i : Nat) (s : BitVec 32) :
    iter (2 * i + 1) s = pw (2 * i + 1) * s + C * geo (2 * i + 1) ∧ iter (2 * i + 2) s = pw (2 * i + 2) * s + C * geo (2 * i + 2) :=
  ⟨iter_closed _ _, iter_closed _ _⟩

end AudioProofs

#print axioms AudioProofs.jump2
#print axioms AudioProofs.trunc_error_lt_one
