"""Exercise renderer selection, including upgrades from manual R41/R42 groups."""
import itertools
import pathlib
import subprocess
import tempfile
import unittest


class Experiments(unittest.TestCase):
    def test_selection(self):
        root = pathlib.Path(__file__).resolve().parents[1]
        source = (root / "tools/android/bionic/run-bionic.sh").read_text()
        section = source[source.index("export GOW3_READBACK_LINEAR="):
                         source.index("export GOW2018_FILTER_GEOMETRY=")]
        timing = source[source.index("export GOW3_DIRECT_MEMORY_ACCESS="):
                        source.index("export GOW3_COPY_GPU_BUFFERS=")]
        script = """set -eu
runtime=$1
shift
action=$1
shift
setting() {
  case "$1" in
    gow2018_readback_mode) echo "$mode" ;;
    gow2018_test_pipe) echo "$pipe" ;;
    gow2018_material_vrs) echo "$vrs" ;;
    gow2018_gpu_timing) echo "$profile" ;;
    gow2018_dma) [ "$legacy" = missing ] || echo "$legacy" ;;
    gow2018_light_mask) echo "$old" ;;
    *) echo 1 ;;
  esac
}
while read mode pipe vrs profile use_tu old legacy; do
LD_LIBRARY_PATH=$runtime/lib
""" + section + timing + """
echo "result ${LD_LIBRARY_PATH%%:*} $GOW2018_CONST1K $GOW2018_UPLOAD $GOW2018_BATCH4 $GOW3_DRAW_PIPE $GOW2018_LABELS $GOW2018_IB $GOW2018_URGENT $GOW3_READBACKS $GOW3_READBACK_LINEAR $GOW2018_ASYNC_FAULT $GOW2018_PREFETCH $GOW2018_BALANCED $GOW2018_LIGHT_MASK $GOW2018_HDR_PIPELINE $GOW2018_MATERIAL_VRS $GOW3_GPU_PROFILE $GOW3_DIRECT_MEMORY_ACCESS"
done
"""
        with tempfile.TemporaryDirectory() as temp:
            variant = pathlib.Path(temp) / "parallel"
            variant.mkdir()
            (variant / "libgow3gpu.so").touch()
            cases = list(itertools.product((0, 1, 2, 3, 4, 5, 9), (0, 1), (0, 1),
                                           (0, 1), (0, 1), (0, 1, 3, 14, 15), (0, 1, "missing")))
            for action in ("game", "precompile", "vulkan"):
                out = subprocess.check_output(["sh", "-c", script, "test", temp, action],
                                              text=True, input="".join(" ".join(map(str, c))+"\n" for c in cases))
                results = [x.split()[1:] for x in out.splitlines() if x.startswith("result ")]
                self.assertEqual(len(results), len(cases))
                for case, result in zip(cases, results):
                    mode, pipe, vrs, profile, tu, old, legacy = case
                    b = int(mode == 3)
                    game = int(action == "game")
                    expected = [0, 0, 0, 1, game*(1-b), 0, 0, b, 0, b, b, b, 1-b, 1-b, 0, game*profile, 0]
                    self.assertEqual(result, [str(variant), *map(str, expected)], case)

    def test_turnip_depth_preference(self):
        root = pathlib.Path(__file__).resolve().parents[1]
        source = (root / "tools/android/bionic/run-bionic.sh").read_text()
        section = source[source.index('if [ "$use_tu" = 1 ] && [ "$(setting gow2018_depth_fix)'):
                         source.index('echo "GOW2018 profile:')]
        script = 'set -eu\nuse_tu=$1\nsetting() { echo "$pref"; }\n' + section + 'printf "%s" "$TU_DEBUG"'
        for tu, pref, flags in itertools.product(("0","1"), ("","0","1"), ("","perf","perf,nolrz")):
            actual = subprocess.check_output(["sh", "-c", script, "test", tu],
                                             env={"pref":pref,"TU_DEBUG":flags}, text=True)
            if tu == pref == "1" and "nolrz" not in flags.split(","):
                flags = (flags + "," if flags else "") + "nolrz"
            self.assertEqual(actual, flags)
