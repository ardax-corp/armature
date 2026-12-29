"""Verify slot selection against actual addresses, including mask boundaries."""
import ctypes as c
import random
import sys

rng = random.Random(42)
module = c.CDLL(sys.argv[1])
base = 4096
for size in (8, 24, 40, 136):
    for k in (1, 2, 7, 63, 64, 65, 128):
        choose = getattr(module, f"pick{size}_{k}")
        choose.argtypes = (c.c_uint64, c.POINTER(c.c_uint64))
        choose.restype = c.c_uint64
        pool = [base + size * j for j in range(k + 1)]
        pointers = c.c_uint64 * k
        for free in range(k + 1):
            occupied = pool[:free] + pool[free + 1:]
            rng.shuffle(occupied)
            assert choose(base, pointers(*occupied)) == free, (size, k, free)
        # A merge can supply duplicates and pointers from unrelated sites.
        for trial in range(200):
            occupied = [rng.choice(pool) if rng.randrange(2) else rng.getrandbits(64)
                        for _ in range(k)]
            index = choose(base, pointers(*occupied))
            assert index <= k and pool[index] not in occupied, (size, k, trial)
print("Closure slot selection passed through 128 incoming handles")
