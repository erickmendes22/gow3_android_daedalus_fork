# Host checks for sparse mapping

Run from the project root on 64-bit Linux with no game or Android build.
Use a disposable process with space for the sparse address reservation.

    d=$(mktemp -d)
    cc -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections tests/r147/prt.c -o "$d/prt"
    printf '1100000000 98304\n1300000000 262144\n4210000000 262144\n' | "$d/prt"
    c++ -std=c++20 -O2 -fsanitize=undefined tests/r147/sparse.cpp -o "$d/sparse"
    "$d/sparse"
    python3 -m unittest discover -s tests -p test_gow2018.py

The C harness accepts one hex PRT offset and decimal byte count per line.
Only use valid aligned offsets within the guest PRT aperture. It simulates a
late competing host mapping and checks the original boot page after reuse.
Keep input logs private. The C++ harness uses synthetic partitions. It checks
that pages do not alias and that compaction preserves all block translations.
It cannot reproduce a device fault on a real GPU.
