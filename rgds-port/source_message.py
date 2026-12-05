"""MM message type/declaration separation; never generate game messages."""
import subprocess

PROBE = b'''#define _LANGUAGE_C 1
#define PORT_RGDS_NATIVE 1
#include <stddef.h>
#include <stdint.h>
#include "include/message_data_static.h"
#include "include/message_data_static.h"
_Static_assert(offsetof(MessageTableEntry, textId) == 0, "text ID");
_Static_assert(offsetof(MessageTableEntry, typePos) == 2, "type/position");
_Static_assert(offsetof(MessageTableEntry, segment) == 8, "native pointer alignment");
_Static_assert(sizeof(MessageTableEntry) == 16, "native table stride");
int main(void) {
    const char data[] = { 7, 0 };
    MessageTableEntry entry = { 1, 2, data };
    return entry.textId != 1 || entry.typePos != 2 || entry.segment[0] != 7;
}
'''
CONSUMER = '''#if defined(PORT_RGDS_NATIVE) && defined(__LP64__)
#define RGDS_MM_MESSAGE_DECLARATIONS 1
#endif
#include "message_data_static.h"
#if defined(PORT_RGDS_NATIVE) && defined(__LP64__)
#undef RGDS_MM_MESSAGE_DECLARATIONS
#endif'''


def need(ok, message):
    if not ok:
        raise ValueError(message)


def check(scratch, tree, source, row):
    """Use actual converted headers and an isolated synthetic declaration test.

    The synthetic message IDs are fixture inputs only; they are never added to
    the converted donor, a title object, or a release.
    """
    consumer = (tree / "src/code/z_message.c").read_text()
    need(consumer.count(CONSUMER) == 1, "message table consumer lacks exact opt-in")
    probe = scratch / "message-type-probe.c"
    exe = scratch / "message-type-probe"
    probe.write_bytes(PROBE)
    flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined"]

    def compile_at(root, *extra):
        return subprocess.run(["cc", *flags, "-I", str(root), "-I", str(root / "include"),
                               *extra, str(probe), "-o", str(exe)], capture_output=True, text=True)

    bad = compile_at(source)
    need(bad.returncode != 0 and "text/message_data.h" in bad.stderr,
         "original header must require extracted text")
    good = compile_at(tree)
    need(good.returncode == 0, "type-only header failed: " + good.stderr)
    subprocess.run([str(exe)], check=True)

    # Reinclude the header after it has already been consumed for types, as
    # happens through global.h. Opt-in must still require the real data.
    prefix = PROBE.split(b"_Static_assert", 1)[0]
    declaration_probe = prefix + CONSUMER.encode() + b'\n'
    declaration_probe += b'''static const char *first = _message_0x1234;
static const char *second = _message_0x2345_staff;
const char _message_0x1234[] = { 7, 0 };
const char _message_0x2345_staff[] = { 9, 0 };
int main(void) { return first[0] != 7 || second[0] != 9; }
'''
    probe.write_bytes(declaration_probe)
    missing = compile_at(tree)
    need(missing.returncode != 0 and "text/message_data.h" in missing.stderr,
         "opt-in must reject missing extracted messages")
    fixture = scratch / "message-declarations-fixture"
    (fixture / "text").mkdir(parents=True, exist_ok=True)
    (fixture / "text/message_data.h").write_text("DEFINE_MESSAGE(0x1234, 0, 0, ignored)\n")
    (fixture / "text/message_data_staff.h").write_text("DEFINE_MESSAGE(0x2345, 0, 0, ignored)\n")
    good = compile_at(tree, "-I", str(fixture))
    need(good.returncode == 0, "opt-in did not restore declarations: " + good.stderr)
    subprocess.run([str(exe)], check=True)
    probe.write_bytes(PROBE.replace(b"#define PORT_RGDS_NATIVE 1\n", b""))
    legacy = compile_at(tree)
    need(legacy.returncode != 0 and "text/message_data.h" in legacy.stderr,
         "legacy mode must still require extracted messages")
    return {"host_lp64": "PASS", "ubsan": "PASS", "negative_original": "PASS",
            "message_dependency": "PASS", "missing_payload_rejected": "PASS",
            "scope": "real type header and late opt-in; synthetic declarations only in host test"}, PROBE
