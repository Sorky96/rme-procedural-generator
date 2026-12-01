"""Verify procedural reference docs against the source in this checkout."""
import argparse
import ast
from functools import lru_cache
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[3]
CORE = "source/procedural/core/"
DIALOG = "source/ui/dialogs/terrain_generator_dialog.cpp"
LEARNING = "source/ui/dialogs/style_learning_dialog.cpp"
TOKEN = re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|(?<![\w\x27])\x27(?:\\.|[^\x27\\])*\x27')
STRING = r'"(?:\\.|[^"\\])*"'
STRING_SEQUENCE = rf'{STRING}(?:(?:\s*PERMILLE\s*|\s*){STRING})*'
IDENTIFIER = r'[A-Za-z_]\w*'
TYPE = rf'(?:{IDENTIFIER}\s*::\s*)*{IDENTIFIER}(?:\s*<[^;(){{}}]+>)?'
DELIMITERS = re.compile(r'[(){}\[\]]')


class ExtractionError(ValueError):
    """A source construct expected by the checker could no longer be read."""


def read(path):
    return (ROOT / path).read_text(encoding="utf-8-sig")


def cpp(path):
    return TOKEN.sub(lambda match: blank(match[0]) if match[0].startswith(("//", "/*")) else match[0], read(path))


def blank(value):
    return re.sub(r'[^\n]', ' ', value)


@lru_cache(maxsize=8)
def without_literals(source):
    return TOKEN.sub(lambda match: blank(match[0]), source)


def nonempty(label, values):
    if not values:
        raise ExtractionError(f"source extraction found no {label}")
    return values


def required(label, values):
    return nonempty(label, set(values))


def between(text, first, last):
    start = text.find(first)
    if start < 0:
        raise ExtractionError(f"source extraction could not find {first!r}")
    return text[start + len(first):].split(last, 1)[0]


def code_spans(document):
    return re.findall(r'(?<!`)`([^`\n]+)`(?!`)', document)


def missing(expected, documented, label):
    return [f"missing {label} {name!r}" for name in sorted(set(expected) - set(documented))]


def matching_delimiter(code, start):
    """Find the closing token in code whose comments and literals are masked."""
    closing = {"(": ")", "{": "}", "[": "]"}
    stack = []
    for token in DELIMITERS.finditer(code, start):
        char = token[0]
        if char in closing:
            stack.append(closing[char])
        elif not stack or stack.pop() != char:
            break
        elif not stack:
            return token.start()
    raise ExtractionError(f"source extraction found an unbalanced {code[start]!r}")


def braced_body(source, prefix, label, *, match_literals=False):
    code = without_literals(source)
    start = re.search(prefix + r'\s*\{', source if match_literals else code)
    if start is None:
        raise ExtractionError(f"source extraction could not find {label}")
    opening = start.end() - 1
    return source[opening + 1:matching_delimiter(code, opening)]


def separated(source, separator):
    """Split at separators outside strings, comments and nested delimiters."""
    code = without_literals(source)
    start = 0
    nested_end = -1
    for token in re.finditer(r'[({\[]|' + re.escape(separator), code):
        if token.start() <= nested_end:
            continue
        if token[0] == separator:
            yield source[start:token.start()]
            start = token.end()
        else:
            nested_end = matching_delimiter(code, token.start())
    yield source[start:]


def fields(source, name):
    body = braced_body(source, rf'\bstruct\s+{name}\b', name)
    names = []
    for statement in separated(body, ";"):
        statement = statement.strip()
        if not statement or re.match(r'\w+\s+operator\b', statement):
            continue
        declaration = re.fullmatch(rf'{TYPE}\s+({IDENTIFIER}.*)', statement, re.DOTALL)
        if declaration is None:
            raise ExtractionError(f"source extraction could not read {name} field declaration {statement!r}")
        # These records use simple declarators, optionally sharing a type and default values.
        for field in separated(declaration[1], ","):
            member = re.fullmatch(rf'\s*({IDENTIFIER})\s*(?:=\s*.+|\{{.*\}})?', field, re.DOTALL)
            if member is None:
                raise ExtractionError(f"source extraction could not read {name} field {field.strip()!r}")
            names.append(member[1])
    return nonempty(f"{name} fields", names)


def control_names(source, pattern):
    return (args.split('"')[1] for args in calls(source, pattern) if re.match(r'\s*"terrain-[\w-]+"', args))


def controls():
    dialog = cpp(DIALOG)
    named = set()
    for helper in ("SetName", "spin", "text", "brushChoice", "reportList"):
        named.update(required(f"{helper} controls", control_names(dialog, rf'\b{helper}')))
    named.update(required("feedback buttons", re.findall(rf'\bfeedbackButton\s*\(\s*{STRING}\s*,\s*"(terrain-[\w-]+)"', dialog)))
    sliders = required("slider bindings", (args.strip() for args in calls(dialog, r'\bwithSlider')
                                           if re.fullmatch(rf'\s*{IDENTIFIER}\s*', args)))
    for member in sliders:
        name, = required(f"spin control for {member}", control_names(dialog, rf'\b{member}\s*=\s*spin'))
        named.add(name + "-slider")
    # Presets visit only notebook pages and accept input widgets, excluding explicit names.
    pages_start = re.search(r'\bsection\s*\(\s*"Area"', dialog)
    pages_end = re.search(r'\bhost\s*=\s*this\s*;', dialog[pages_start.end():]) if pages_start else None
    if not pages_end:
        raise ExtractionError("source extraction could not find the terrain notebook pages")
    pages = dialog[pages_start.end():pages_start.end() + pages_end.start()]
    preset = set()
    for helper in ("spin", "text", "brushChoice"):
        preset.update(required(f"preset {helper} controls", control_names(pages, rf'\b{helper}')))
    for widget in ("Choice", "CheckBox"):
        preset.update(required(f"preset wx{widget} controls", control_names(
            pages, rf'\bnewd?\s+wx{widget}\s*\([^;]+;\s*\w+\s*->\s*SetName')))
    excluded = braced_body(dialog, r'\bbool\s+presetExcluded\s*\([^)]*\)', "presetExcluded")
    preset.difference_update(required("preset exclusions", re.findall(r'"(terrain-[\w-]+)"', excluded)))
    named.update(required("notebook sections", (match[1] for args in calls(dialog, r'\bsection')
                                                if (match := re.match(r'\s*"([^"]+)"', args)))))
    named.update(required("configuration hints", re.findall(r'\b(\w+_hint_|client_label_)\s*=\s*label\s*\(', dialog)))
    return named, required("supported preset keys", preset)


def check_formats(document):
    profile_source = cpp(CORE + "style_profile.cpp")
    profile = braced_body(profile_source, r'\bparseProfile\s*\([^)]*\)', "parseProfile")
    tags = required("profile record tags", re.findall(r'\btype\s*==\s*"([^"]+)"', profile))
    tags.update(required("profile subrecord tags", re.findall(r'\bf\s*\[\s*[12]\s*\]\s*==\s*"([^"]+)"', profile)) - {"-"})
    tags.update(required("doodad kinds", literals(braced_body(
        profile, r'\bstd\s*::\s*string_view\s+names\s*\[\s*\d+\s*\]\s*=', "doodad kinds"))))
    tags.update(required("profile tuning columns", re.findall(r'\btuning\s*\.\s*(\w+)\s*=\s*v\s*\[', profile)))
    tags.update(required("profile numeric columns", re.findall(
        r'\bparse(?:Unsigned|U32|Int|I64)\s*\(\s*f\s*\[[^\]]+\]\s*,\s*(?:\w+\s*(?:\.|->)\s*)+(\w+)', profile)))
    tags.update(required("profile kind names", literals(braced_body(profile_source, r'\bkindNames', "kindNames"))))
    metric_names = braced_body(cpp(CORE + "candidate_score.h"), r'\bcandidateMetricNames', "candidateMetricNames")
    tags.update(required("candidate metric names", literals(metric_names)))
    raw_parser = braced_body(cpp(CORE + "doodad_class.cpp"), r'\brawDecorId\s*\([^)]*\)\s*noexcept', "rawDecorId")
    raw_types = required("raw decoration types", re.findall(r'\bword\s*\.\s*starts_with\s*\(\s*"(\w+:)"', raw_parser))
    tags.update(f"raw:{kind}<id>" for kind in raw_types)

    # The parser aggregate-initializes the cell from positional numbers and appends the remaining item IDs.
    structure = braced_body(profile, r'\bif\s*\(\s*type\s*==\s*"structure"[^{}]*\)', "structure reader",
                            match_literals=True)
    cell = re.search(rf'\b({IDENTIFIER})\s+({IDENTIFIER})\s*\{{\s*numbers\s*\[\s*0\s*\]',
                     without_literals(structure))
    if cell is None:
        raise ExtractionError("source extraction found no structure cell aggregate")
    cell_type, cell_var = cell.groups()
    initializers = braced_body(structure, rf'\b{cell_type}\s+{cell_var}', "structure cell initializer")
    members = fields(cpp(CORE + "style_profile.h"), cell_type)
    columns = required("positional structure cell columns", (
        i for i, value in enumerate(separated(initializers, ","))
        if re.fullmatch(r'\s*numbers\s*\[\s*\d+\s*\]\s*', value)))
    if max(columns) >= len(members):
        raise ExtractionError(f"source extraction found more initializer columns than {cell_type} fields")
    cell_fields = {members[column] for column in columns}
    cell_fields.update(required("structure cell item list", re.findall(
        rf'\b{cell_var}\s*\.\s*(\w+)\s*\.\s*push_back\s*\(', without_literals(structure))))
    structure_fields = required("structure cell-list and water-mask columns", re.findall(
        r'\bstructure\s*\.\s*(\w+)\s*\.\s*push_back\s*\(', without_literals(structure)))
    structure_row = re.search(r'^\|\s*\x60structure\x60\s*\|.*$', document, re.MULTILINE)
    errors = missing(cell_fields | structure_fields, code_spans(structure_row[0]) if structure_row else [],
                     "structure field")
    for path, names in [
        ("style_profile.h", "profileSchema"),
        ("terrain_preset.h", "terrainPresetSchema"),
        ("terrain_preset.cpp", "keyPrefix"),
        ("copy_guard.h", "copyIndexSchema copyIndexSchemaV2 copyProjection copyFingerprintKind"),
    ]:
        for name in names.split():
            tags.update(required(f"{name} value", re.findall(rf'\b{name}\s*=\s*"([^"]+)"', cpp(CORE + path))))
    index = braced_body(cpp(CORE + "copy_guard.cpp"), r'\bparseCopyIndex\s*\([^)]*\)(?:\s*try)?', "parseCopyIndex")
    # Space-delimited records use named C++ lvalues for otherwise unnamed positional columns.
    tags.update(required("copy index stream fields", set(re.findall(
        r'>>\s*(?:(?:index|r)\s*\.\s*)?(\w+)', index)) - {"extra", "word"}))
    tags.update(required("copy index record names", re.findall(r'"(\w+)\s*"', index)))
    tags.update(required("copy index payload", re.findall(r'\bauto\s+(payload)\b', index)))
    tags.update(required("copy index schema field", re.findall(r'\bindex\s*\.\s*(schema)\s*=', index)))
    fingerprint = braced_body(cpp(CORE + "similarity.cpp"), r'\bparseFingerprint\s*\([^)]*\)(?:\s*try)?',
                              "parseFingerprint")
    tags.update(required("fingerprint numeric fields", re.findall(r'\bnumber\s*\(\s*line\s*,\s*"(\w+)="', fingerprint)))
    tags.update(required("fingerprint record names", re.findall(r'\bline\s*\.\s*starts_with\s*\(\s*"([^"]+) "', fingerprint)))
    tags.update(required("fingerprint hashes", re.findall(r'\bf\s*\.\s*(hashes)\b', fingerprint)))
    tags.update(controls()[1])
    return errors + missing(tags, code_spans(document), "format field")


def check_configuration(document):
    header = cpp(CORE + "generation.h")
    names = set()
    for struct in ("GenerationConfig", "GenerationRegion", "SurfaceTuning", "DecorTuning"):
        names.update(fields(header, struct))
    return missing(names | controls()[0], code_spans(document), "configuration field/control")


def literals(expression):
    for sequence in re.findall(STRING_SEQUENCE, expression):
        parts = re.findall(rf'{STRING}|PERMILLE', sequence)
        value = "".join("‰" if part == "PERMILLE" else ast.literal_eval(part) for part in parts)
        if value.strip():
            yield value


def calls(source, pattern):
    """Yield the arguments of matching calls, skipping strings and balanced nested parentheses."""
    code = without_literals(source)
    for match in re.finditer(rf'(?:{pattern})\s*\(', code):
        yield source[match.end():matching_delimiter(code, match.end() - 1)]


def statement_values(source, prefix):
    """Read through the terminating semicolon, even for wrapped expressions."""
    code = without_literals(source)
    for match in re.finditer(rf'(?:{prefix})([^;]+);', code):
        yield source[match.start(1):match.end(1)]


def prompt_values(source):
    for args in calls(source, r'\bwxGenericMessageDialog\s+\w+'):
        arguments = separated(args, ",")
        next(arguments)  # Parent window.
        yield next(arguments, "")


def messages():
    """Collect diagnostics at their presentation/forwarding sites, including composed literals."""
    found = {}

    def add(path, expressions, label=None):
        values = set()
        for expression in expressions:
            for literal in literals(expression):
                values.add(literal.strip())
        if label:
            required(label, values)
        for value in values:
            found.setdefault(value, path)

    dialog = cpp(DIALOG)
    add(DIALOG, re.findall(rf'\breturn\s+((?:[^;"]|{STRING})+);', between(dialog, "const wxString staleMessage", "template <typename... Alternatives>")))
    # The first constant's name is consumed by between().
    add(DIALOG, re.findall(r'\bconst wxString \w+Message\s*=\s*((?:[^;"]|' + STRING + r')+);', dialog))
    add(DIALOG, (args for args in calls(dialog, r'(?<!::)\bSetStatus') if not re.search(r',\s*false\s*$', args)))
    add(DIALOG, re.findall(rf'\breturn\s+((?:[^;"]|{STRING})+);', between(dialog, " applyPresetValue(", "} // namespace")))
    add(DIALOG, statement_values(dialog, r'\b(?:const\s+wxString\s+message\s*=|hint\s*\+=|'
                                 r'if\s*\(\s*!skipped\.empty\(\)\s*\)\s*message\s*\+=)'), "dialog message values")
    add(DIALOG, calls(dialog, r'\w+_hint_->SetLabel|client_label_->SetLabel|std::unexpected'))
    add(DIALOG, (args for args in calls(dialog, r'candidate_list_->SetItem') if "hardFail" in args))
    add(DIALOG, (args for args in calls(dialog, r'std\s*::\s*format') if args.lstrip().startswith('"{} - cannot be used:')))
    add(DIALOG, re.findall(r'compare_reduced_ \?\s*(' + STRING + r')', dialog))
    add(DIALOG, re.findall(r'\b(?:hint =|text \+=)\s*("(?:Style profiles need|No style profiles| Not in the loaded client)[^"]+")', dialog))
    add(DIALOG, (args for args in calls(dialog, r'SetToolTip')
                 if re.search(r'can leave a|cannot be chosen|entire series refused', args, re.IGNORECASE)))
    add(DIALOG, (args for args in calls(dialog, r'\bSetStatus')
                 if args.lstrip().startswith(('"Preview cancelled', '"Preset not saved'))))
    add(DIALOG, calls(dialog, r'(?<!::)\bConfirm'), "preset confirmation prompts")
    learning = cpp(LEARNING)
    add(LEARNING, calls(learning, r'(?<!::)\bStatus'), "learning status messages")
    add(LEARNING, prompt_values(learning), "learning dialog prompts")
    for path in sorted((ROOT / "source/procedural").rglob("*")):
        if path.suffix not in {".cpp", ".h"}:
            continue
        rel = path.relative_to(ROOT).as_posix()
        source = cpp(rel)
        add(rel, (args for args in calls(source, r'\bstd::unexpected|\bthrow std::(?:runtime_error|logic_error|invalid_argument)')
                  if not re.search(r'\.starts_with\("[a-z][\w-]*/"\)', args)))
        if "/tools/" in rel:
            add(rel, statement_values(source, r'\bstd\s*::\s*cerr\b\s*<<'))
            add(rel, (args for args in calls(source, r'std\s*::\s*format') if args.lstrip().startswith('"score-error:')))
        if path.name in {"style_eval_main.cpp", "style_fit_main.cpp"}:
            # These tools report skipped folds in JSON, in addition to writing refusals to stderr.
            reports = calls(source, r'\bfinish') if path.name == "style_eval_main.cpp" else statement_values(source, r'\breport\s*\+=')
            reasons = required(f"{path.name} report refusals", (
                reason for report in reports for value in literals(report)
                for reason in re.findall(r'"(?:reason|error)"\s*:\s*"([^"]+)"', value)))
            for reason in reasons:
                found.setdefault(reason, rel)
    add(LEARNING, calls(learning, r'\bstd::unexpected'))
    for filename, first, last in [
        ("copy_guard.cpp", "const char* copyStateName", "std::expected<Fingerprint"),
        ("copy_guard.cpp", "const char* copyEditErrorText", "std::expected<CopyIndex, CopyEditError>"),
        ("terrain_preset.cpp", "const char* presetErrorText", "bool validPresetKey"),
        ("terrain_preset.cpp", "const char* presetSaveErrorText", "std::expected<void, PresetSaveError>"),
        ("style_profile_set.cpp", "const auto reason", "++offer.notUsable"),
        ("style_profile_set.cpp", "profileAssetProblem(", "ProfileOffer offerProfiles("),
        ("copy_guard.h", "copyIndexRebuildHint =", "struct CopyReference"),
    ]:
        add(CORE + filename, [between(cpp(CORE + filename), first, last)])
    add(CORE + "copy_guard.cpp", re.findall(r'file\.problem\s*=([^;]+);', cpp(CORE + "copy_guard.cpp")))
    report = cpp(CORE + "terrain_report.cpp")
    add(CORE + "terrain_report.cpp", calls(report, r'\bblock|(?:report\.warnings|out)\.push_back'))
    add(CORE + "terrain_report.cpp", [between(report, " poiNames {", "};")])
    return {msg: path for msg, path in found.items() if re.search(r'[A-Za-z0-9]', msg) and msg != "raw:"}


def check_troubleshooting(document):
    documented = set(code_spans(document))
    return [f"{path}: missing diagnostic {message!r}"
            for message, path in sorted(messages().items()) if " ".join(message.split()) not in documented]


def declares_symbol(source, symbol):
    """Recognize the type, variable and function declarations used as reference anchors."""
    code = without_literals(source)
    name = re.escape(symbol)
    if re.search(rf'\b(?:class|struct|enum(?:\s+class)?)\s+{name}\b\s*[:{{;]', code):
        return True
    boundary = r'(?:^|[;{}])\s*(?:\[\[[^\]]+\]\]\s*)*'
    qualifiers = r'(?:(?:inline|static|constexpr|consteval|const|extern)\s+)*'
    expression = r'(?:return|co_return|co_await|co_yield|throw|new|delete|else|do)'
    typed = rf'{qualifiers}(?!{expression}\b){TYPE}(?:\s+|\s*[*&]+\s*)'
    scoped = rf'(?:{IDENTIFIER}\s*::\s*)*'
    if re.search(rf'{boundary}{typed}{name}\b\s*(?:[={{;]|\[)', code):
        return True
    # Out-of-line constructors have a repeated class name in place of a return type.
    prefix = rf'(?:{typed}{scoped}|{scoped}{name}\s*::\s*)'
    for match in re.finditer(rf'{boundary}{prefix}{name}\s*\(', code):
        end = matching_delimiter(code, match.end() - 1)
        if re.match(r'\s*(?:(?:const|try)\b\s*|noexcept\b\s*(?:\([^()]*\)\s*)?)*(?:[;{:]|=\s*(?:delete|default)\b)', code[end + 1:]):
            return True
    return False


def check_references(document, sections):
    errors = []
    parts = re.split(r'^## (.+)$', document, flags=re.MULTILINE)
    bodies = dict(zip(parts[1::2], parts[2::2]))
    for section in sections:
        # A bare identifier proves nothing; each section must anchor at least one path#symbol declaration.
        if not any("#" in span for span in code_spans(bodies.get(section, ""))):
            errors.append(f"missing path#symbol reference in section {section!r}")
    # Backticks are reserved for code references in these two documents.
    sources = [path for path in (ROOT / "source").rglob("*") if path.suffix in {".cpp", ".h", ".hpp"}]
    corpus = "\n".join(TOKEN.sub(" ", read(path)) for path in sources)
    identifiers = set(re.findall(r'\b[A-Za-z_]\w*\b', corpus))
    for reference in code_spans(document):
        path, separator, symbol = reference.partition("#")
        if separator or "/" in path or "." in path:
            target = (ROOT / path).resolve()
            if not target.is_relative_to(ROOT) or not target.exists():
                errors.append(f"missing path {path!r}")
            elif separator and (not target.is_file() or not declares_symbol(cpp(path), symbol)):
                errors.append(f"missing declaration or definition of {symbol!r} in {path}")
        else:
            parts = path.split("::")
            if not all(part in identifiers for part in parts) or (len(parts) > 1 and not re.search(rf'\b{re.escape(path)}\b', corpus)):
                errors.append(f"missing symbol {path!r}")
    for path in re.findall(r'\]\(([^\s)#]+)(?:#[^)]*)?\)', document):
        if "://" not in path:
            target = (ROOT / "docs/procedural" / path).resolve()
            if not target.is_relative_to(ROOT) or not target.is_file():
                errors.append(f"missing link {path!r}")
    return errors


CHECKS = {
    "formats": ("FORMATS.md", check_formats),
    "configuration": ("CONFIGURATION.md", check_configuration),
    "troubleshooting": ("TROUBLESHOOTING.md", check_troubleshooting),
    "extending": ("EXTENDING.md", lambda document: check_references(
        document, ("Add a biome", "Add a feature pass", "Add a metric"))),
    "architecture": ("ARCHITECTURE.md", lambda document: check_references(
        document, ("Preview", "Validate, place and save", "Learn and configure"))),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("check", choices=CHECKS)
    parser.add_argument("--document", type=Path, help="check a replacement Markdown file against the same source")
    args = parser.parse_args()
    name, check = CHECKS[args.check]
    path = args.document or ROOT / "docs/procedural" / name
    try:
        errors = check(path.read_text(encoding="utf-8-sig"))
    except ExtractionError as error:
        errors = [str(error)]
    for error in errors:
        print(f"{path.name}: {error}", file=sys.stderr)
    return bool(errors)


if __name__ == "__main__":
    sys.exit(main())
