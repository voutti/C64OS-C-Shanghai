import contextlib
import io
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "scripts"))
import generate_c64os_sdk as sdk


class SDKGenerationTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def source(self, name, text):
        path = self.root / "include/v1.09/os" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="ascii")
        return path

    def populate(self):
        for source, module in sdk.SOURCES.values():
            text = "value = $01\n"
            if module:
                text += f"{module} = $100-(2*5)\ncall_ = $1234\n"
            self.source(source, text)

    def run_main(self, *arguments):
        result = subprocess.CompletedProcess([], 0, stdout="a" * 40 + "\n")
        with (
            mock.patch.object(sys, "argv", ["generate", "--sdk", str(self.root), *arguments]),
            mock.patch.object(sdk.subprocess, "run", return_value=result),
            contextlib.redirect_stdout(io.StringIO()),
            contextlib.redirect_stderr(io.StringIO()) as errors,
        ):
            status = sdk.main()
        return status, errors.getvalue()

    def test_numeric_syntax_and_comments(self):
        path = self.source("h/test.h", "; comment\nselector = $100-(2*9)\nmask=%1010 ; bits\nsize=16\n")
        self.assertEqual(sdk.read_constants(path), {"SELECTOR": 238, "MASK": 10, "SIZE": 16})

    def test_invalid_input_is_not_silently_skipped(self):
        for text, error in (
            ("value=$1\nVALUE=$2", "duplicate C name"),
            ("value=$10000", "16-bit range"),
            ("value=-1", "16-bit range"),
            ("value=other_symbol", "unsupported constant expression"),
            ("value=__import__('os')", "unsupported constant expression"),
            ("value=1/2", "unsupported constant expression"),
            ("macro .segment", "expected a constant assignment"),
            ("; empty", "no constants found"),
        ):
            with self.subTest(text=text):
                path = self.source("h/test.h", text)
                with self.assertRaisesRegex(ValueError, error):
                    sdk.read_constants(path)

    def test_namespacing_and_word_sized_link_offsets(self):
        sources = {
            "SCREEN": ("s/screen.s", None),
            "KERNAL_SCREEN": ("h/screen.h", "lscr"),
        }
        self.source("s/screen.s", "value=$12\n")
        self.source("h/screen.h", "value=$34\nlscr=$100-(2*5)\ncall_=$1234\n")
        with mock.patch.object(sdk, "SOURCES", sources):
            text = sdk.generate_header(self.root, "1.09", "a" * 40)
        self.assertIn("#define C64OS_SDK_SCREEN_VALUE 0x0012\n", text)
        self.assertIn("#define C64OS_SDK_KERNAL_SCREEN_VALUE 0x0034\n", text)
        self.assertIn(
            "#define C64OS_SDK_KERNAL_SCREEN_CALL_LINK C64OS_SDK_KERNAL_SCREEN_LSCR, "
            "(C64OS_SDK_KERNAL_SCREEN_CALL_ & 0xff), (C64OS_SDK_KERNAL_SCREEN_CALL_ >> 8)\n",
            text,
        )

    def test_missing_source_preserves_previous_header(self):
        output = self.root / "output.h"
        output.write_text("previous header\n")
        status, errors = self.run_main("--output", str(output))
        self.assertEqual(status, 1)
        self.assertIn("SDK generation failed:", errors)
        self.assertIn("app.s", errors)
        self.assertEqual(output.read_text(), "previous header\n")

    def test_invalid_module_or_link_collision_is_rejected(self):
        sources = {"KERNAL_SCREEN": ("h/screen.h", "lscr")}
        for text, error in (
            ("call_=$3\n", "invalid module selector"),
            ("lscr=$100\ncall_=$3\n", "invalid module selector"),
            ("lscr=$f6\ncall_=$3\ncall_link=$1\n", "link name collision"),
        ):
            with self.subTest(text=text), mock.patch.object(sdk, "SOURCES", sources):
                self.source("h/screen.h", text)
                with self.assertRaisesRegex(ValueError, error):
                    sdk.generate_header(self.root, "1.09", "a" * 40)

    def test_check_detects_stale_output_without_changing_it(self):
        self.populate()
        output = self.root / "output.h"
        self.assertEqual(self.run_main("--output", str(output))[0], 0)
        stamp = output.stat().st_mtime_ns
        self.assertEqual(self.run_main("--output", str(output))[0], 0)
        self.assertEqual(output.stat().st_mtime_ns, stamp)
        self.assertEqual(self.run_main("--output", str(output), "--check")[0], 0)
        output.write_text("stale\n")
        status, errors = self.run_main("--output", str(output), "--check")
        self.assertEqual(status, 1)
        self.assertIn("stale header", errors)
        self.assertEqual(output.read_text(), "stale\n")

    @unittest.skipUnless(shutil.which("oscar64"), "requires Oscar64")
    def test_oscar_rejects_mismatched_sdk_layout(self):
        source = self.root / "bad-layout.c"
        source.write_text(
            f'#include "{(sdk.ROOT / "generated/c64os_sdk.h").as_posix()}"\n'
            "#undef C64OS_SDK_SCREEN_SLINDX\n"
            "#define C64OS_SDK_SCREEN_SLINDX 0\n"
            f'#include "{(sdk.ROOT / "c64os.h").as_posix()}"\n'
            "int main(void) { return 0; }\n",
            encoding="ascii",
        )
        result = subprocess.run(
            ["oscar64", "-n", "-O1", "-tm=c64", f"-o={self.root / 'layout.prg'}", str(source)],
            capture_output=True, text=True,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertRegex(result.stdout + result.stderr, r"static assertion failed:.*index")


if __name__ == "__main__":
    unittest.main()
