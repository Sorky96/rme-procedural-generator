"""Verify procedural reference docs against the source in this checkout."""
import argparse
import ast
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


def read(path):
    return (ROOT / path).read_text(encoding="utf-8-sig")


def cpp(path):
    return TOKEN.sub(lambda match: "\n" * match[0].count("\n") if match[0].startswith(("//", "/*")) else match[0], read(path))


def between(text, first, last):
    return text.split(first, 1)[1].split(last, 1)[0]


def code_spans(document):
    return re.findall(r'(?<!`)`([^`\n]+)`(?!`)', document)


def missing(expected, documented, label):
    return [f"missing {label} {name!r}" for name in sorted(set(expected) - set(documented))]


def controls():
    dialog = cpp(DIALOG)
    named = set(re.findall(r'(?:SetName|spin|text|brushChoice|reportList)\("(terrain-[\w-]+)"', dialog))
    named.update(re.findall(r'feedbackButton\("[^"]+", "(terrain-[\w-]+)"', dialog))
    for member in re.findall(r'withSlider\((\w+)\)', dialog):
        name = re.search(rf'\b{member}\s*=\s*spin\("(terrain-[\w-]+)"', dialog)[1]
        named.add(name + "-slider")
    # Presets visit only notebook pages and accept input widgets, excluding explicit names.
    pages = between(dialog, 'section("Area"', 'host = this;')
    preset = set(re.findall(r'(?:spin|text|brushChoice)\("(terrain-[\w-]+)"', pages))
    preset.update(re.findall(r'newd? wx(?:Choice|CheckBox)\([^;]+;\s*\w+->SetName\("(terrain-[\w-]+)"', pages))
    excluded = between(dialog, "bool presetExcluded(", "std::string presetValueOf(")
    preset.difference_update(re.findall(r'"(terrain-[\w-]+)"', excluded))
    named.update(re.findall(r'section\("([^"]+)"', dialog))
    named.update(re.findall(r'\b(\w+_hint_|client_label_)\s*=\s*label\(', dialog))
    return named, preset


def check_formats(document):
    profile = between(cpp(CORE + "style_profile.cpp"), " parseProfile(", "StylePalette choosePalette(")
    tags = set(re.findall(r'(?:\btype|\bf\[1\]|\bf\[2\])\s*==\s*"([^"]+)"', profile)) - {"-"}
    tags.update(re.findall(STRING, between(profile, 'std::string_view names[3] = {', '};')))
    tags.update(re.findall(r'\btuning\.(\w+)\s*=\s*v\[', profile))
    tags.update(re.findall(r'parse(?:Unsigned|U32|Int|I64)\(f\[[^\]]+\],\s*(?:\w+(?:\.|->))+(\w+)', profile))
    tags.update(re.findall(STRING, cpp(CORE + "style_profile.cpp").split("kindNames ", 1)[1].split(";", 1)[0]))
    tags = {tag.strip('"') for tag in tags}
    for path, names in [
        ("style_profile.h", "profileSchema"),
        ("terrain_preset.h", "terrainPresetSchema"),
        ("terrain_preset.cpp", "keyPrefix"),
        ("copy_guard.h", "copyIndexSchema copyIndexSchemaV2 copyProjection copyFingerprintKind"),
    ]:
        for name in names.split():
            tags.add(re.search(rf'\b{name}\s*=\s*"([^"]+)"', cpp(CORE + path))[1])
    index = between(cpp(CORE + "copy_guard.cpp"), " parseCopyIndex(", " readCopyIndex(")
    # Space-delimited records use named C++ lvalues for otherwise unnamed positional columns.
    tags.update(re.findall(r'>>\s*(?:index\.|r\.)?(\w+)', index))
    tags.difference_update({"extra", "word"})
    tags.update(re.findall(r'"(\w+)\s*"', index))
    tags.update(re.findall(r'\bauto\s+(payload)\b', index))
    tags.update(re.findall(r'index\.(schema)\s*=', index))
    fingerprint = between(cpp(CORE + "similarity.cpp"), " parseFingerprint(", "} // namespace")
    tags.update(re.findall(r'number\(line, "(\w+)="', fingerprint))
    tags.update(re.findall(r'line\.starts_with\("([^"]+) "', fingerprint))
    tags.update(re.findall(r'\bf\.(hashes)\b', fingerprint))
    tags.update(controls()[1])
    return missing(tags, code_spans(document), "format field")


def check_configuration(document):
    header = cpp(CORE + "generation.h")
    names = set()
    for struct in ("GenerationConfig", "GenerationRegion", "SurfaceTuning", "DecorTuning"):
        body = between(header, f"struct {struct} {{", "};")
        names.update(re.findall(r'^\s*\w+\s+(\w+)\s*(?:=(?!=)|;)', body, re.MULTILINE))
    return missing(names | controls()[0], code_spans(document), "configuration field/control")


def literals(expression):
    for sequence in re.findall(STRING_SEQUENCE, expression):
        parts = re.findall(rf'{STRING}|PERMILLE', sequence)
        value = "".join("‰" if part == "PERMILLE" else ast.literal_eval(part) for part in parts)
        if value.strip():
            yield value


def calls(source, pattern):
    """Yield the arguments of matching calls, skipping strings and balanced nested parentheses."""
    tokens = re.compile(rf'{TOKEN.pattern}|[()]')
    for match in re.finditer(rf'(?:{pattern})\s*\(', source):
        depth = 1
        for token in tokens.finditer(source, match.end()):
            if token[0] == "(":
                depth += 1
            elif token[0] == ")":
                depth -= 1
                if depth == 0:
                    yield source[match.end():token.start()]
                    break


def messages():
    """Collect diagnostics at their presentation/forwarding sites, including composed literals."""
    found = {}

    def add(path, expressions):
        for expression in expressions:
            for literal in literals(expression):
                found.setdefault(literal.strip(), path)

    dialog = cpp(DIALOG)
    add(DIALOG, re.findall(rf'\breturn\s+((?:[^;"]|{STRING})+);', between(dialog, "const wxString staleMessage", "template <typename... Alternatives>")))
    # The first constant's name is consumed by between().
    add(DIALOG, re.findall(r'\bconst wxString \w+Message\s*=\s*((?:[^;"]|' + STRING + r')+);', dialog))
    add(DIALOG, (args for args in calls(dialog, r'(?<!::)\bSetStatus') if not re.search(r',\s*false\s*$', args)))
    add(DIALOG, re.findall(rf'\breturn\s+((?:[^;"]|{STRING})+);', between(dialog, " applyPresetValue(", "} // namespace")))
    add(DIALOG, re.findall(r'(?:const wxString message =|hint \+=|if \(!skipped\.empty\(\)\) message \+=)([^\n]+)', dialog))
    add(DIALOG, calls(dialog, r'\w+_hint_->SetLabel|client_label_->SetLabel|std::unexpected'))
    add(DIALOG, (args for args in calls(dialog, r'candidate_list_->SetItem') if "hardFail" in args))
    add(DIALOG, (args for args in calls(dialog, r'std::format') if args.startswith('"{} - cannot be used:')))
    add(DIALOG, re.findall(r'compare_reduced_ \?\s*(' + STRING + r')', dialog))
    add(DIALOG, re.findall(r'\b(?:hint =|text \+=)\s*("(?:Style profiles need|No style profiles| Not in the loaded client)[^"]+")', dialog))
    add(DIALOG, (args for args in calls(dialog, r'SetToolTip')
                 if re.search(r'can leave a|cannot be chosen|entire series refused', args, re.IGNORECASE)))
    add(DIALOG, re.findall(r'SetStatus\(("(?:Preview cancelled|Preset not saved)[^"]+")', dialog))
    learning = cpp(LEARNING)
    add(LEARNING, calls(learning, r'(?<!::)\bStatus'))
    for path in sorted((ROOT / "source/procedural").rglob("*")):
        if path.suffix not in {".cpp", ".h"}:
            continue
        rel = path.relative_to(ROOT).as_posix()
        source = cpp(rel)
        add(rel, (args for args in calls(source, r'\bstd::unexpected|\bthrow std::(?:runtime_error|logic_error|invalid_argument)')
                  if not re.search(r'\.starts_with\("[a-z][\w-]*/"\)', args)))
        if "/tools/" in rel:
            add(rel, re.findall(rf'std::cerr(?:{STRING}|[^;"\n])*', source))
            add(rel, (args for args in calls(source, r'std::format') if args.startswith('"score-error:')))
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


def check_references(document):
    errors = []
    # Backticks are reserved for code references in these two documents.
    sources = [path for path in (ROOT / "source").rglob("*") if path.suffix in {".cpp", ".h", ".hpp"}]
    corpus = "\n".join(cpp(path.relative_to(ROOT)) for path in sources)
    # Ignore comments and string literals when checking identifier tokens.
    corpus = TOKEN.sub(" ", corpus)
    identifiers = set(re.findall(r'\b[A-Za-z_]\w*\b', corpus))
    for reference in code_spans(document):
        path, separator, symbol = reference.partition("#")
        if separator or "/" in path or "." in path:
            target = (ROOT / path).resolve()
            if not target.is_relative_to(ROOT) or not target.exists():
                errors.append(f"missing path {path!r}")
            elif separator and (not target.is_file() or symbol not in re.findall(r'\b[A-Za-z_]\w*\b', TOKEN.sub(" ", cpp(path)))):
                errors.append(f"missing symbol {symbol!r} in {path}")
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
    "extending": ("EXTENDING.md", check_references),
    "architecture": ("ARCHITECTURE.md", check_references),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("check", choices=CHECKS)
    parser.add_argument("--document", type=Path, help="check a replacement Markdown file against the same source")
    args = parser.parse_args()
    name, check = CHECKS[args.check]
    path = args.document or ROOT / "docs/procedural" / name
    errors = check(path.read_text(encoding="utf-8-sig"))
    for error in errors:
        print(f"{path.name}: {error}", file=sys.stderr)
    return bool(errors)


if __name__ == "__main__":
    sys.exit(main())
