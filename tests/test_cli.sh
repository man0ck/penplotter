#!/usr/bin/env bash
set -euo pipefail

PLOTTER="./plotter"
if [[ ! -x "$PLOTTER" ]]; then
    echo "[FAIL] $PLOTTER executable not found. Run 'make' first." >&2
    exit 1
fi

TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

TEST_IMG="$TMPDIR/test.png"

python3 - "$TEST_IMG" <<'PY'
import pathlib, struct, sys, zlib

out_path = pathlib.Path(sys.argv[1])
w, h = 16, 16
rows = bytearray()
for y in range(h):
    rows.append(0)
    for x in range(w):
        if x < 8 and y < 8:
            rows += bytes((220, 30, 30))
        elif x >= 8 and y < 8:
            rows += bytes((30, 180, 40))
        elif x < 8 and y >= 8:
            rows += bytes((30, 60, 220))
        else:
            rows += bytes((20, 20, 20))

def chunk(tag, data):
    return (
        struct.pack(">I", len(data))
        + tag
        + data
        + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    )

ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
png = (
    b"\x89PNG\r\n\x1a\n"
    + chunk(b"IHDR", ihdr)
    + chunk(b"IDAT", zlib.compress(bytes(rows)))
    + chunk(b"IEND", b"")
)
out_path.write_bytes(png)
PY

PASS_COUNT=0

assert_contains() {
    local haystack="$1"
    local needle="$2"
    local label="$3"
    if ! grep -Fq -- "$needle" <<<"$haystack"; then
        echo "[FAIL] $label: expected output to contain '$needle'" >&2
        echo "--- Captured Output ---" >&2
        printf '%s\n' "$haystack" >&2
        echo "-----------------------" >&2
        exit 1
    fi
}

echo "=== Pen Plotter CLI & Guided Mode Integration Tests ==="

# 1. --help
out="$("$PLOTTER" --help)"
assert_contains "$out" "Guided Mode" "cli_help"
echo "[PASS] cli_help"
PASS_COUNT=$((PASS_COUNT + 1))

# 2. --dry-run
out="$("$PLOTTER" --dry-run "$TEST_IMG" rgbk --preview "$TMPDIR/cli.png")"
assert_contains "$out" "DRY-RUN SUMMARY" "cli_dry_run"
if [[ ! -s "$TMPDIR/cli.png" ]]; then
    echo "[FAIL] cli_dry_run: $TMPDIR/cli.png not created or empty" >&2
    exit 1
fi
echo "[PASS] cli_dry_run"
PASS_COUNT=$((PASS_COUNT + 1))

# 3. Unknown option gives guided setup tip and non-zero exit
set +e
out="$("$PLOTTER" --unknown-flag 2>&1)"
rc=$?
set -e
if [[ $rc -eq 0 ]]; then
    echo "[FAIL] cli_unknown_flag: expected non-zero exit code" >&2
    exit 1
fi
assert_contains "$out" "without arguments for the guided setup" "cli_unknown_flag"
echo "[PASS] cli_unknown_flag"
PASS_COUNT=$((PASS_COUNT + 1))

# 4. Wizard preview flow (Menu 3 = Preview only, Menu 5 = Quit)
out="$(printf '3\n%s\n3\n%s\n\n\n5\n' "$TEST_IMG" "$TMPDIR/wiz.png" | "$PLOTTER")"
assert_contains "$out" "DRY-RUN SUMMARY" "wizard_preview_flow"
assert_contains "$out" "Goodbye!" "wizard_preview_flow"
if [[ ! -s "$TMPDIR/wiz.png" ]]; then
    echo "[FAIL] wizard_preview_flow: $TMPDIR/wiz.png not created or empty" >&2
    exit 1
fi
echo "[PASS] wizard_preview_flow"
PASS_COUNT=$((PASS_COUNT + 1))

# 5. Wizard EOF handling
out="$(printf '3\n' | "$PLOTTER")"
assert_contains "$out" "Goodbye!" "wizard_eof_clean_exit"
echo "[PASS] wizard_eof_clean_exit"
PASS_COUNT=$((PASS_COUNT + 1))

# 6. Wizard invalid inputs and 'q' cancel
out="$(printf '9\n3\nnope.png\nq\n5\n' | "$PLOTTER")"
assert_contains "$out" "File not found" "wizard_invalid_and_cancel"
assert_contains "$out" "Cancelled" "wizard_invalid_and_cancel"
echo "[PASS] wizard_invalid_and_cancel"
PASS_COUNT=$((PASS_COUNT + 1))

# 7. Wizard plot validation (port check, Z-offset bounds + comma decimal, cancel before start)
out="$(printf '1\n%s\n\n/dev/does_not_exist\n/dev/null\n5\n-0,1\n\n\nn\n2\n5\n' "$TEST_IMG" | "$PLOTTER")"
assert_contains "$out" "Port not found" "wizard_plot_validation"
assert_contains "$out" "Safety limit" "wizard_plot_validation"
assert_contains "$out" "Pen Pressure   : -0.10 mm" "wizard_plot_validation"
assert_contains "$out" "Cancelled" "wizard_plot_validation"
echo "[PASS] wizard_plot_validation"
PASS_COUNT=$((PASS_COUNT + 1))

# 8. Wizard folder browsing via -i flag
out="$(printf '3\n%s\n1\n\n%s\n\n\n5\n' "$TMPDIR" "$TMPDIR/wiz2.png" | "$PLOTTER" -i)"
assert_contains "$out" "Browsing folder" "wizard_folder_browsing"
if [[ ! -s "$TMPDIR/wiz2.png" ]]; then
    echo "[FAIL] wizard_folder_browsing: $TMPDIR/wiz2.png not created or empty" >&2
    exit 1
fi
echo "[PASS] wizard_folder_browsing"
PASS_COUNT=$((PASS_COUNT + 1))

# 9. CLI --resume --dry-run status display
JOB_FILE="$TMPDIR/sample.plotjob"
cat > "$JOB_FILE" <<EOF
version=1
image_path=$TEST_IMG
serial_port=/dev/null
color_mode=rgbk
z_offset=-0.1000
target_width=16
target_height=16
pass_count=4
pass_status_0=1
pass_status_1=0
pass_status_2=0
pass_status_3=0
completed_dots=64
completed_seconds=25.000
mesh_enabled=1
mesh_x_min=62.0000
mesh_x_max=77.0000
mesh_y_min=30.0000
mesh_y_max=45.0000
mesh_z_pen_ref=10.0000
mesh_delta_fl=-0.0500
mesh_delta_fr=0.0500
mesh_delta_br=0.0200
mesh_delta_bl=-0.0200
mesh_min_delta=-0.0500
mesh_max_delta=0.0500
EOF

out="$("$PLOTTER" --resume "$JOB_FILE" --dry-run --preview "$TMPDIR/resume.png")"
assert_contains "$out" "[DONE]" "cli_resume_dry_run"
assert_contains "$out" "[NEXT]" "cli_resume_dry_run"
assert_contains "$out" "[PENDING]" "cli_resume_dry_run"
assert_contains "$out" "DRY-RUN SUMMARY" "cli_resume_dry_run"
if [[ ! -s "$TMPDIR/resume.png" ]]; then
    echo "[FAIL] cli_resume_dry_run: $TMPDIR/resume.png not created or empty" >&2
    exit 1
fi
echo "[PASS] cli_resume_dry_run"
PASS_COUNT=$((PASS_COUNT + 1))

# 10. Wizard resume flow (Menu 2)
out="$(printf '2\n%s\n1\n/dev/null\n-0,15\ny\n1\nn\n2\n5\n' "$JOB_FILE" | "$PLOTTER")"
assert_contains "$out" "MULTI-STAGE JOB STATUS" "wizard_resume_flow"
assert_contains "$out" "RESUME JOB SUMMARY" "wizard_resume_flow"
assert_contains "$out" "Next pass only (Pass 2: GREEN)" "wizard_resume_flow"
assert_contains "$out" "2-point paper hover check" "wizard_resume_flow"
assert_contains "$out" "Full 5-point interactive" "wizard_resume_flow"
assert_contains "$out" "Cancelled" "wizard_resume_flow"
echo "[PASS] wizard_resume_flow"
PASS_COUNT=$((PASS_COUNT + 1))

# 11. Wizard staged multi-color setup (Menu 1 -> CMYK -> Multi-stage)
out="$(printf '1\n%s\n4\n2\n%s\n/dev/null\n-0,1\n\n\nn\n2\n5\n' "$TEST_IMG" "$TMPDIR/staged.plotjob" | "$PLOTTER")"
assert_contains "$out" "Multi-stage (save & ask after each color)" "wizard_staged_plot_setup"
assert_contains "$out" "$TMPDIR/staged.plotjob" "wizard_staged_plot_setup"
assert_contains "$out" "Cancelled" "wizard_staged_plot_setup"
echo "[PASS] wizard_staged_plot_setup"
PASS_COUNT=$((PASS_COUNT + 1))

echo ""
echo "Integration test summary: ${PASS_COUNT}/${PASS_COUNT} passed."
