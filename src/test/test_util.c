#include <ns-harness.h>
#include <ns-util.h>
#include <stdlib.h>
#include <string.h>

static void test_parse_int(void) {
    long v = 0;
    CHECK(ns_parse_int("0", &v) && v == 0L);
    CHECK(ns_parse_int("42", &v) && v == 42L);
    CHECK(ns_parse_int("-23", &v) && v == -23L);
    CHECK(ns_parse_int("21436138964", &v) && v == 21436138964L);
    CHECK(!ns_parse_int("", &v));
    CHECK(!ns_parse_int(NULL, &v));
    CHECK(!ns_parse_int("abc", &v));
    CHECK(!ns_parse_int("13x", &v));
}

static void test_parse_float(void) {
    float v = 0.0f;
    CHECK(ns_parse_float("0", &v) && feq(v, 0.0f));
    CHECK(ns_parse_float("1.5", &v) && feq(v, 1.5f));
    CHECK(ns_parse_float("-0.25", &v) && feq(v, -0.25f));
    CHECK(!ns_parse_float("", &v));
    CHECK(!ns_parse_float(NULL, &v));
    CHECK(!ns_parse_float("abc", &v));
    CHECK(!ns_parse_float("1.5x", &v));
}

static void test_trim(void) {
    char a[] = "  zoot  ";
    char b[] = "foobar";
    char c[] = " foo@*(&#ba r  ";
    char d[] = "";
    char e[] = "   ";

    CHECK_EQ_STR(ns_trim(a), "zoot");
    CHECK_EQ_STR(ns_trim(b), "foobar");
    CHECK_EQ_STR(ns_trim(c), "foo@*(&#ba r");
    CHECK(*ns_trim(d) == '\0');
    CHECK(*ns_trim(e) == '\0');
}

static void check_san(const char* in, const char* want) {
    char buf[256];
    ns_copy_sanitized(buf, sizeof buf, in);
    CHECK_EQ_STR(buf, want);
}

static void test_pass_through(void) {
    check_san("", "");
    check_san("hello", "hello");
    check_san("/usr/bin/ls", "/usr/bin/ls");

    // Markup characters are preserved.
    check_san("a<b>&c", "a<b>&c");

    check_san("caf\xC3\xA9", "caf\xC3\xA9"); // 2-byte é
    check_san(
        "\xE4\xB8\xAD"
        "x",
        "\xE4\xB8\xAD"
        "x"
    ); // 3-byte 中

    check_san("\xF0\x9F\x98\x80", "\xF0\x9F\x98\x80"); // 4-byte 😀

    check_san("e\xCC\x81", "e\xCC\x81"); // e + U+0301
    check_san(
        "a\xC3\xA9"
        "b",
        "a\xC3\xA9"
        "b"
    );
}

static void test_c0_del(void) {
    check_san("\x01", "?");
    check_san("\x09", "?");
    check_san("\x1B", "?");
    check_san("\x7F", "?");
    check_san(
        "a\x1B"
        "b",
        "a?b"
    );

    check_san("\r\n", "??");
}

static void test_c1(void) {
    check_san("\xC2\x80", "?"); // U+0080 PAD
    check_san("\xC2\x85", "?"); // U+0085 NEL
    check_san("\xC2\x9B", "?"); // U+009B CSI (8-bit)
    check_san("\xC2\x9D", "?"); // U+009D OSC (8-bit)
    check_san("\xC2\x9F", "?"); // U+009F APC

    check_san(
        "\xC2\x9B"
        "10A",
        "?10A"
    );

    check_san(
        "\xC2\x9D"
        "52;c;AAAA",
        "?52;c;AAAA"
    );
}

static void test_bidi(void) {
    check_san("\xD8\x9C", "");     // U+061C ALM
    check_san("\xE2\x80\x8E", ""); // U+200E LRM
    check_san("\xE2\x80\x8F", ""); // U+200F RLM
    check_san("\xE2\x80\xAA", ""); // U+202A LRE
    check_san("\xE2\x80\xAB", ""); // U+202B RLE
    check_san("\xE2\x80\xAC", ""); // U+202C PDF
    check_san("\xE2\x80\xAD", ""); // U+202D LRO
    check_san("\xE2\x80\xAE", ""); // U+202E RLO
    check_san("\xE2\x81\xA6", ""); // U+2066 LRI
    check_san("\xE2\x81\xA7", ""); // U+2067 RLI
    check_san("\xE2\x81\xA8", ""); // U+2068 FSI
    check_san("\xE2\x81\xA9", ""); // U+2069 PDI

    check_san("photo\xE2\x80\xAEgpj.exe", "photogpj.exe");
    check_san(
        "a\xE2\x80\xAA"
        "b\xE2\x80\xAC"
        "c",
        "abc"
    );
}

static void test_invisible(void) {
    check_san("\xC2\xAD", "");         // U+00AD soft hyphen
    check_san("\xE2\x80\x8B", "");     // U+200B ZWSP
    check_san("\xE2\x80\x8C", "");     // U+200C ZWNJ
    check_san("\xE2\x80\x8D", "");     // U+200D ZWJ
    check_san("\xE2\x80\xA8", "");     // U+2028 line separator
    check_san("\xE2\x80\xA9", "");     // U+2029 paragraph separator
    check_san("\xE2\x81\xA0", "");     // U+2060 word joiner
    check_san("\xE2\x81\xA1", "");     // U+2061 function application
    check_san("\xE2\x81\xA4", "");     // U+2064 invisible plus
    check_san("\xEF\xBB\xBF", "");     // U+FEFF BOM
    check_san("\xEF\xB8\x80", "");     // U+FE00 VS1
    check_san("\xEF\xB8\x8F", "");     // U+FE0F VS16
    check_san("\xEF\xB7\x90", "");     // U+FDD0 noncharacter
    check_san("\xEF\xB7\xAF", "");     // U+FDEF noncharacter
    check_san("\xEF\xBF\xBE", "");     // U+FFFE noncharacter
    check_san("\xEF\xBF\xBF", "");     // U+FFFF noncharacter
    check_san("\xF3\xA0\x80\x80", ""); // U+E0000 tag
    check_san("\xF3\xA0\x81\xBF", ""); // U+E007F tag

    // Invisibles embedded between normal characters
    check_san(
        "a\xEF\xBB\xBF"
        "b",
        "ab"
    );

    check_san(
        "a\xE2\x80\x8B"
        "b",
        "ab"
    );

    check_san(
        "e\xE2\x80\x8B"
        "xe",
        "exe"
    );
}

static void test_malformed_utf8(void) {
    check_san("\x80", "?");
    check_san("\x80\x80", "??");
    check_san("\xBF", "?"); // last continuation

    check_san("\xC0\x80", "??");
    check_san("\xC1\xBF", "??");

    check_san("\xE0\x80\xAF", "???"); // overlong '/'
    check_san("\xE0\x9F\xBF", "???");

    check_san("\xED\xA0\x80", "???"); // U+D800
    check_san("\xED\xBF\xBF", "???"); // U+DFFF

    check_san("\xF0\x80\x80\xAF", "????");

    check_san("\xF4\x90\x80\x80", "????"); // would be U+110000
    check_san("\xF4\xBF\xBF\xBF", "????");

    check_san("\xF5", "?");
    check_san("\xFE", "?");
    check_san("\xFF", "?");

    check_san("\xC3", "?");           // 2-byte lead, no continuation
    check_san("\xE2\x80", "??");      // 3-byte lead, 1 continuation
    check_san("\xF0\x9F\x98", "???"); // 4-byte lead, 2 continuations

    check_san(
        "a\xC3"
        "b",
        "a?b"
    );

    check_san(
        "a\xE2\x80"
        "b",
        "a??b"
    );
}

static void test_truncation(void) {
    {
        char b[1] = {'X'};
        ns_copy_sanitized(b, 0, "abc");
        CHECK(b[0] == 'X');
    }

    {
        char b[1] = {'X'};
        ns_copy_sanitized(b, 1, "abc");
        CHECK(b[0] == '\0');
    }

    {
        char b[2];
        ns_copy_sanitized(b, 2, "abc");
        CHECK_EQ_STR(b, "a");
    }

    {
        char b[3];
        ns_copy_sanitized(b, 3, "abcd");
        CHECK_EQ_STR(b, "ab");
    }

    {
        char b[2];
        ns_copy_sanitized(b, 2, "\xC3\xA9"); // "é" needs 2 bytes + NUL
        CHECK_EQ_STR(b, "");
    }

    {
        char b[3];
        ns_copy_sanitized(b, 3, "\xC3\xA9"); // fits exactly
        CHECK_EQ_STR(b, "\xC3\xA9");
    }

    {
        char b[3];
        ns_copy_sanitized(b, 3, "a\xC3\xA9"); // "a" fits, "é" does not
        CHECK_EQ_STR(b, "a");
    }
}

static void test_escape_injection(void) {
    check_san("\x1B]52;c;Zm9vYmFy\x07", "?]52;c;Zm9vYmFy?");

    check_san(
        "\x1B]8;;http://bad.example\x1B\\click\x1B]8;;\x1B\\",
        "?]8;;http://bad.example?\\click?]8;;?\\"
    );

    check_san("\x1B]0;fake\x07", "?]0;fake?");
    check_san("\x1B[10A", "?[10A");
    check_san("\x1B[2J", "?[2J");
    check_san("hello\x1B[2Jworld", "hello?[2Jworld");

    check_san(
        "\x1B\x1B"
        "[31m",
        "??"
        "[31m"
    );
}

static void test_markup_passthrough(void) {
    check_san("<script>alert(1)</script>", "<script>alert(1)</script>");
    check_san("a & b", "a & b");
    check_san("x < y > z", "x < y > z");
    check_san(
        "<\x1B"
        ">",
        "<?>"
    );
}

static void test_predicates(void) {
    // ns_is_bidi_control
    CHECK(ns_is_bidi_control((const unsigned char*)"\xD8\x9C"));
    CHECK(ns_is_bidi_control((const unsigned char*)"\xE2\x80\x8E"));
    CHECK(ns_is_bidi_control((const unsigned char*)"\xE2\x80\x8F"));
    CHECK(ns_is_bidi_control((const unsigned char*)"\xE2\x80\xAA"));
    CHECK(ns_is_bidi_control((const unsigned char*)"\xE2\x80\xAE"));
    CHECK(ns_is_bidi_control((const unsigned char*)"\xE2\x81\xA6"));
    CHECK(ns_is_bidi_control((const unsigned char*)"\xE2\x81\xA9"));
    CHECK(!ns_is_bidi_control((const unsigned char*)"a"));
    CHECK(!ns_is_bidi_control((const unsigned char*)"\xE2\x80\x8B")
    ); // ZWSP, not bidi

    // ns_is_invisible_control
    CHECK(ns_is_invisible_control((const unsigned char*)"\xC2\xAD"));
    CHECK(ns_is_invisible_control((const unsigned char*)"\xE2\x80\x8B"));
    CHECK(ns_is_invisible_control((const unsigned char*)"\xEF\xBB\xBF"));
    CHECK(ns_is_invisible_control((const unsigned char*)"\xF3\xA0\x80\x80"));
    CHECK(!ns_is_invisible_control((const unsigned char*)"a"));
    CHECK(!ns_is_invisible_control((const unsigned char*)"\xE2\x80\x8E")
    ); // LRM, not invisible
}

int main(void) {
    test_parse_int();
    test_parse_float();
    test_trim();

    // sanitization
    test_pass_through();
    test_c0_del();
    test_c1();
    test_bidi();
    test_invisible();
    test_malformed_utf8();
    test_truncation();
    test_escape_injection();
    test_markup_passthrough();
    test_predicates();
    //

    return test_summary();
}
