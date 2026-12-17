/*
 * cr_platform_ranges_draft.h - Carrottus: a range reserved, in each
 * native-API enum a backend reports, for a platform's own API, named only by
 * that platform's private build (card X63, Q5 a).
 *
 * DRAFT, not approved. Version 4, 2026-12-17.
 * Card: the workspace's DECISIONS.md, "Decided", "2026-11-30 · X63"
 * (Q5 a); this repository's CLAUDE.md, "Decided 2026-11-30 with you (card
 * X63)". Review card: named in the workspace's
 * prompts/owed_drafts_11_x63_record.md.
 *   Version 1: the first. 2, lens 1 (every enum a backend reports);
 *   3, lens 2 (widths, the misuse harness, the tests); 4, lens 3 (what
 *   a caller sees), after which the early stop held.
 *   Findings: the workspace's prompts/owed_drafts_11_x63_record.md.
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * "Since 0.7.0" below is what CARROTTUS_VERSION reads when it is built,
 * 0.8.0 if v0.7.0 is tagged first; the build writes it.
 *
 * Written against include/crinput.h, include/craudio.h, include/crgpu.h and
 * include/crcore.h as read on 2026-12-17 (carrottus 0.7.0, untagged; commit
 * e9a0ffd), the front ends and backends that report each value
 * (src/crinput.c, src/audio/backends/, src/gpu/crgpushared.c), and abi.txt.
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. It compiles after the real headers: an [ADDED]
 * constant is declared here as the header would declare it (an anonymous
 * enum of the header's own form, or a macro where the header's neighbours
 * are macros), since nothing of the real headers declares it; text that
 * changes without a declaration is a comment marked [CHANGED]. Checked with
 *   clang/gcc -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang/gcc -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * after crcore.h, crinput.h, craudio.h and crgpu.h, with each platform's
 * definitions (CARROTTUS_PLATFORM_LINUX=1; _WIN32=1 and _WINDOWS=1;
 * _APPLE=1; _APPLE=1 and _WATCHOS=1, with a stub TargetConditionals.h).
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * A platform whose SDK is under NDA gets a private backend, in a private
 * repository, joining the build through a folder the build names (card X63,
 * Q2 and Q3). Such a backend reports which native API it is, through the
 * same getters every backend answers. Today every value those getters can
 * return is named in the public headers, and the enums are append-only and
 * frozen from 1.0. So a private backend could only:
 *   - take a public name (b in the card): a public repository names a
 *     platform before, or without, its maker's say; or
 *   - add a value in its own copy of the header (c): the private build's
 *     public headers then differ from the ones `check.sh abi` reads, and the
 *     value may collide with the next public one.
 * A documented range in each such enum, from 0x10000, leaves every public
 * value below it and every private one in it. It names nothing, costs a
 * comment and a constant per enum, and must be in before 1.0 freezes them.
 * The private folder names its value inside the range in a header of its
 * own, as crgpu_<api>_natives.h names an API's own types.
 *
 * No public result code is reserved: a platform failure maps to an existing
 * CR_RESULT, its own number going to the instance's message callback (card
 * S10). The hooks that let a private backend into the build (X63 Q3) and
 * into Carrottus Input's dispatch (Q4) are not drafted: they are built with
 * the first private backend, from its SDK.
 *
 * The enums a backend reports, read whole in each public header (the
 * record's lens 1 lists every typedef'd enum and why the rest aren't):
 *   - CRINPUT_NATIVE_API (crinput.h): the caller chooses it in the desc,
 *     crinput_instance_get_native_api() reports it. Reserved here.
 *   - CRAUDIO_NATIVE_API (craudio.h): the same pair. Reserved here.
 *   - CRGPU_NATIVE_API (crgpu.h): the one backend compiled in,
 *     crgpu_instance_get_native_gpu_api() reports it. Reserved here.
 *   - CRGPU_SHADER_FORMAT (crgpu.h): the encoding of a module's code, which
 *     is the native API's own ("each backend takes exactly one"), reported
 *     per adapter as a bit in CRGPU_SHADER_FORMATS. A private graphics API
 *     of its own takes a format of its own (the card's Q3 a:
 *     "`cr_shaders.cmake` takes a shader step from the same folder, for a
 *     format of its own"). Reserved here,
 *     with one bit of the mask (the record's Q2 asks whether it belongs in
 *     this card).
 *   - CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT (crgpu.h): the API's
 *     own instance layout, which
 *     crgpu_device_get_acceleration_structure_instance_layout() reports.
 *     Reserved here.
 *   - CR_PLATFORM_ERROR_SOURCE (crcore.h): which numbering a platform code
 *     is in. Not reserved here (the record's Q1): S10's approved draft
 *     (cr_platform_error_draft.h) packs it into 16 bits of a pending slot;
 *     a numbering crcore.h doesn't list is CR_PLATFORM_ERROR_SOURCE_OTHER,
 *     its comment widened below (Carrottus Net's dns_sd and Avahi
 *     backends already use it so).
 *
 * The range, the same in each enum:
 *   - from 0x10000 (the card's number), far past any public value: the
 *     highest today is 5 (CRAUDIO_NATIVE_API_REMOTEIO);
 *   - to 0x7FFFFFFF, so every value is a non-negative 32-bit signed integer:
 *     a binding that maps these typedefs to a signed 32-bit integer (an
 *     enum's usual underlying type in C# and Kotlin) reads each the same;
 *   - no public value is ever added in it, and none at or past 0x80000000;
 *   - a public build has no value in it: a getter never reports one, and a
 *     desc holding one is refused as an API this build lacks.
 */

/* ===========================================================================
 * crinput.h
 * =========================================================================== */

/* [ADDED] CRINPUT_NATIVE_API_PLATFORM_FIRST, after the enum of
 * CRINPUT_NATIVE_API's values (in its own enum here so it compiles beside
 * the real one; built, it joins that enum, after CRINPUT_NATIVE_API_EVDEV).
 * Why: card X63 Q5 a, above. */
enum {
	/** The first value reserved for a platform's own input API, named by that
	 * platform's private build in a header of its own: values from here to
	 * 0x7FFFFFFF are never given a public name, and no public build reports
	 * or accepts one (crinput_instance_create() refuses one with
	 * CR_RESULT_INVALID_API). A caller that switches on
	 * crinput_instance_get_native_api() treats a value at or past this as a
	 * platform's own API, and a lower value it doesn't know as a newer
	 * public one; neither is a bit position or an index. Since 0.7.0. */
	CRINPUT_NATIVE_API_PLATFORM_FIRST = 0x10000
};

/* [CHANGED] The comment on the "Compile-time configuration" group
 * (crinput_config): after "Anything not defined is 0.", add:
 *   "A platform's own API, in a build of that platform's, has a value from
 *   CRINPUT_NATIVE_API_PLATFORM_FIRST, and its macro is that build's; no
 *   public build has one."
 * Why: the group says which values a build accepts. */

/* [CHANGED] crinput_instance_get_native_api()'s @return: "The instance's
 * native API: a CRINPUT_NATIVE_API_* value, or, in a platform's private
 * build, a value from CRINPUT_NATIVE_API_PLATFORM_FIRST." The @retval
 * stays.
 * Why: what a caller's switch on it must expect is said at the call. */

/* ===========================================================================
 * craudio.h
 * =========================================================================== */

/* [ADDED] CRAUDIO_NATIVE_API_PLATFORM_FIRST, after the enum of
 * CRAUDIO_NATIVE_API's values (built, it joins that enum, after
 * CRAUDIO_NATIVE_API_REMOTEIO). Why: card X63 Q5 a, above. */
enum {
	/** The first value reserved for a platform's own audio API, named by that
	 * platform's private build in a header of its own: values from here to
	 * 0x7FFFFFFF are never given a public name, and no public build reports
	 * or accepts one (craudio_instance_create() refuses one with
	 * CR_RESULT_INVALID_API). A caller that switches on
	 * craudio_instance_get_native_api() treats a value at or past this as a
	 * platform's own API, and a lower value it doesn't know as a newer
	 * public one; neither is a bit position or an index. Since 0.7.0. */
	CRAUDIO_NATIVE_API_PLATFORM_FIRST = 0x10000
};

/* [CHANGED] The comment on the "Compile-time configuration" group
 * (craudio_config): after "Anything not defined is 0.", the same sentence
 * as crinput.h's, with CRAUDIO_NATIVE_API_PLATFORM_FIRST.
 * Why: as crinput.h's. */

/* [CHANGED] craudio_instance_get_native_api()'s @return: "The instance's
 * native API: a CRAUDIO_NATIVE_API_* value, or, in a platform's private
 * build, a value from CRAUDIO_NATIVE_API_PLATFORM_FIRST." The @retval
 * stays.
 * Why: as crinput.h's. */

/* ===========================================================================
 * crgpu.h
 * =========================================================================== */

/* [ADDED] CRGPU_NATIVE_API_PLATFORM_FIRST, after the enum of
 * CRGPU_NATIVE_API's values (built, it joins that enum, after
 * CRGPU_NATIVE_API_METAL). Why: card X63 Q5 a, above. */
enum {
	/** The first value reserved for a platform's own graphics API, named by
	 * that platform's private build in a header of its own: values from here
	 * to 0x7FFFFFFF are never given a public name, and no public build
	 * reports one. A caller that switches on
	 * crgpu_instance_get_native_gpu_api() treats a value at or past this as
	 * a platform's own API, and a lower value it doesn't know as a newer
	 * public one; neither is a bit position or an index. Since 0.7.0. */
	CRGPU_NATIVE_API_PLATFORM_FIRST = 0x10000
};

/* [CHANGED] "Supported Graphics APIs" (CRGPU_API_Constants): "The graphics
 * APIs Carrottus GPU has a public backend for, and the range a platform's
 * own API takes in its private build." Why: it otherwise reads as every
 * value. */

/* [CHANGED] crgpu_instance_get_native_gpu_api()'s @return: "The
 * CRGPU_NATIVE_API of the compiled-in backend (a value from
 * CRGPU_NATIVE_API_PLATFORM_FIRST in a platform's private build), or
 * CRGPU_NATIVE_API_NONE if `instance` is NULL."
 * Why: as crinput.h's. */

/* [ADDED] CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_PLATFORM_FIRST,
 * after the enum of CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT's values
 * (built, it joins that enum, after _COLUMN_MAJOR_72). Why: a platform's
 * own graphics API with ray queries lays its instances out its own way. */
enum {
	/** The first value reserved for a platform's own instance layout, named
	 * and laid out byte by byte by that platform's private build in a header
	 * of its own: values from here to 0x7FFFFFFF are never given a public
	 * name, and no public build reports one. Since 0.7.0. */
	CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_PLATFORM_FIRST = 0x10000
};

/* [CHANGED] crgpu_device_get_acceleration_structure_instance_layout()'s
 * @brief adds: "A `kind` the caller has no writer for (a platform's own
 * among them) is written with
 * crgpu_device_write_acceleration_structure_instances(), which writes every
 * layout its device reports." Why: a caller with one writer per known kind
 * would otherwise write another layout's bytes, with no error. */

/* [ADDED] CRGPU_SHADER_FORMAT_PLATFORM_FIRST, after the enum of
 * CRGPU_SHADER_FORMAT's values (built, it joins that enum, after
 * CRGPU_SHADER_FORMAT_METALLIB). Why: a platform's own graphics API takes
 * code in its own encoding, and crgpu_shader_module_desc::format must be
 * able to name it without a public name (the record's Q2). */
enum {
	/** The first value reserved for a platform's own shader encoding, named
	 * by that platform's private build in a header of its own: values from
	 * here to 0x7FFFFFFF are never given a public name. A device takes one
	 * only in that build, where an adapter's shader_formats has
	 * CRGPU_SHADER_FORMATS_PLATFORM; a public build refuses one with
	 * CR_RESULT_GPU_SHADER_FORMAT_NOT_SUPPORTED. Since 0.7.0. */
	CRGPU_SHADER_FORMAT_PLATFORM_FIRST = 0x10000
};

/* [ADDED] CRGPU_SHADER_FORMATS_PLATFORM, after the typedef of
 * CRGPU_SHADER_FORMATS: a macro, since (1u << 31) is past an enumerator's
 * int range (CRGPU_QUEUE_KIND_* are macros of the same form).
 * Why: CRGPU_SHADER_FORMATS is bit (1u << format), which can't hold a value
 * from 0x10000; the one bit a platform's format is reported as is reserved
 * now, before 1.0 freezes the mask's meaning. One bit is enough: a build has
 * one backend, and a backend takes exactly one format. */
/** A platform's own shader encoding (a CRGPU_SHADER_FORMAT from
 * CRGPU_SHADER_FORMAT_PLATFORM_FIRST): set in an adapter's shader_formats
 * only in that platform's private build, whose header says which format it
 * stands for; a caller without that header has no format to pass, and
 * makes no module there. Never set in a public build; no public format is
 * ever given bit 31. Since 0.7.0. */
#define CRGPU_SHADER_FORMATS_PLATFORM (1u << 31)

/* [CHANGED] CRGPU_SHADER_FORMATS' comment: "A set of CRGPU_SHADER_FORMAT
 * values: bit (1u << format) for a public format (below 31), and
 * CRGPU_SHADER_FORMATS_PLATFORM for a platform's own."
 * [CHANGED] CRGPU_ADAPTER_PROPERTIES::shader_formats' comment: "... exactly
 * one bit, the backend's own (SPIR-V on Vulkan, DXIL on D3D12, a .metallib
 * on Metal; CRGPU_SHADER_FORMATS_PLATFORM in a platform's private build)."
 * [CHANGED] CRGPU_SHADER_FORMAT's comment: "Each backend takes exactly
 * one: SPIR-V on Vulkan, DXIL on D3D12, a .metallib on Metal, a value from
 * CRGPU_SHADER_FORMAT_PLATFORM_FIRST in a platform's private build, ..."
 * Why: each states which bits and values a caller can meet. */

/* ===========================================================================
 * crcore.h
 * =========================================================================== */

/* [CHANGED] CR_PLATFORM_ERROR_SOURCE_OTHER's comment: "A code in a
 * numbering not listed here (an NSError domain, a library's or a platform's
 * own); the text starts with the numbering's name." Its value stays. Why:
 * a private backend's codes go here (the record's Q1), as dns_sd's and
 * Avahi's already do outside today's NSError-only wording. No range in
 * CR_PLATFORM_ERROR_SOURCE, and no CR_RESULT added (card X63 Q5 a: "no
 * public result codes"). */

/* ---------------------------------------------------------------------------
 * Inside (not public; listed so the build is whole)
 * ---------------------------------------------------------------------------
 *
 * - src/gpu/crgpushared.c's crgpu___internal_get_adapter_properties()
 *   writes shader_formats as `1u << crgpu___internal_shader_format()`:
 *   built, the shift goes through one internal function giving
 *   CRGPU_SHADER_FORMATS_PLATFORM for a format at or past
 *   CRGPU_SHADER_FORMAT_PLATFORM_FIRST (a shift by 0x10000 is undefined).
 *   No public backend's value changes.
 * - src/audio/backends/stub/craudiostub.c (a build with no audio API)
 *   returns CR_RESULT_NOT_IMPLEMENTED_YET for every value but NONE: built,
 *   any value that isn't a public CRAUDIO_NATIVE_API_* is
 *   CR_RESULT_INVALID_API there, as on every other backend, and
 *   NOT_IMPLEMENTED_YET is kept for a public API the build lacks.
 * - Otherwise every front end and backend already refuses a value it
 *   doesn't know (crinput.c's crinput_has_api() default; each audio
 *   backend's `desc->native_api !=` check; crgpushared.c's shader format
 *   check), with the codes the comments above state.
 * - Left for the first private backend's hooks (X63 Q3), not built now:
 *   crgpushared.c's crgpu___internal_shader_format() (`#else` METALLIB),
 *   its `code_size % 4` rule for every format but METALLIB,
 *   crgpu___internal_instance_layout() (`#else` ROW_MAJOR_64) and
 *   crgpu___internal_write_instances()' `default: break` (success, nothing
 *   written; the hooks must write the platform's layout, as promised
 *   above); the tests' format scans (crgpu_test_shaders.h:334,
 *   cr_noalloc_tests.c, crgpu_rq_measure.c) and the misuse generator's
 *   `#if` chains for audio and input, each of which finds no private
 *   value.
 *
 * ---------------------------------------------------------------------------
 * ABI (read against abi.txt, 2026-12-17)
 * ---------------------------------------------------------------------------
 *
 * Additions only: five `const` lines (CRINPUT_NATIVE_API_PLATFORM_FIRST,
 * CRAUDIO_NATIVE_API_PLATFORM_FIRST, CRGPU_NATIVE_API_PLATFORM_FIRST,
 * CRGPU_ACCELERATION_STRUCTURE_INSTANCE_LAYOUT_PLATFORM_FIRST,
 * CRGPU_SHADER_FORMAT_PLATFORM_FIRST, each 65536) and one `macro` line
 * (CRGPU_SHADER_FORMATS_PLATFORM (1u << 31)). No existing value, type,
 * field, layout or function changes: no break. What it costs from 1.0 is
 * that 0x10000 to 0x7FFFFFFF of these five enums, and bit 31 of
 * CRGPU_SHADER_FORMATS, are never public.
 *
 * ---------------------------------------------------------------------------
 * Tests (none runs now; each first seen failing at the build)
 * ---------------------------------------------------------------------------
 *
 * R1 to R4 fail first only because the constants don't exist: the
 * refusals they check already hold, and they hold the contract in place.
 * R5 is what fails on a real regression.
 *
 * - R1 (a new tests/cr_platform_ranges_test.c, C, every backend): each
 *   *_PLATFORM_FIRST is 0x10000 and every public value of its enum is
 *   below it, and CRGPU_SHADER_FORMATS_PLATFORM is (1u << 31) and above
 *   (1u << every public format), as static asserts. First seen failing on
 *   Linux (Vulkan, ALSA, evdev): it doesn't compile before the constants
 *   exist.
 * - R2 (crinput_test.c, beside its `desc.native_api = 99` case):
 *   crinput_instance_create() with CRINPUT_NATIVE_API_PLATFORM_FIRST and
 *   with 0x7FFFFFFF returns CR_RESULT_INVALID_API and leaves the output
 *   NULL. First seen failing on Linux (evdev): it doesn't compile before
 *   the constant; the refusal itself already holds.
 * - R3 (craudio_test.c): the same for craudio_instance_create(). First
 *   seen failing on Linux (ALSA), as R2; on the stub (watchOS, Not
 *   verified yet) by its NOT_IMPLEMENTED_YET, until the stub refuses with
 *   INVALID_API (above); craudio_test.c:176's 99 then expects it too.
 * - R4 (crgpu_objects_test.c, needs a GPU, exits 77 without one): each
 *   adapter's shader_formats lacks CRGPU_SHADER_FORMATS_PLATFORM and has
 *   one bit; crgpu_shader_module_create() with format
 *   CRGPU_SHADER_FORMAT_PLATFORM_FIRST returns
 *   CR_RESULT_GPU_SHADER_FORMAT_NOT_SUPPORTED; and the native API and,
 *   with ray queries, the instance layout are below their
 *   *_PLATFORM_FIRST. The mask's one bit is already checked
 *   (crgpu_objects_test.c:11083).
 * - R5 (`check.sh abi`, every machine): from abi.txt, a `const` of these
 *   five enums at or past 65536 other than its *_PLATFORM_FIRST fails, as
 *   does a `CRGPU_SHADER_FORMAT_*` at or past 31. First seen failing with
 *   a value added at 0x10000 by hand. First seen failing on Linux (Vulkan,
 *   RADV): it doesn't compile before the constants.
 * - The misuse harness: no change (the record's lens 2 says what it
 *   generates).
 *
 * ---------------------------------------------------------------------------
 * What was compared
 * ---------------------------------------------------------------------------
 *
 * - Vulkan's registry gives each extension its own block of enum values
 *   (1000000000 + (number - 1) * 1000). One range suffices here: a build
 *   has at most one platform's private backend.
 * - craudio.h's own CRAUDIO_CHANNEL_POSITION_AUX0..AUX_LAST: a documented
 *   range in a public enum.
 * - The crgpu_<api>_natives.h headers: a backend's own names in a header of
 *   their own, the shape the private folder's header follows.
 */
