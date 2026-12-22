"""Apply a `git diff` to a folder, without Git: the toolkit's changes, for scripts/install_game.ps1.

    python scripts/apply_diff.py <file.diff> <folder>

Strict: every line of context must be there, at the place the diff gives (line endings aside). All files are worked out
before the first one is written: a diff that does not fit changes nothing.
"""
import os, re, sys


def bare(line):
    return line.rstrip(b'\r\n')


def files(diff):
    """[(path, is new, [(first old line, [hunk lines])])]"""
    out, lines, i = [], diff.split(b'\n'), 0
    while i < len(lines):
        if lines[i].startswith((b'GIT binary patch', b'rename from', b'deleted file')):
            sys.exit('not handled: %r' % lines[i])
        if lines[i].startswith(b'--- ') and i + 1 < len(lines) and lines[i + 1].startswith(b'+++ b/'):
            hunks, new = [], bare(lines[i]) == b'--- /dev/null'
            path = bare(lines[i + 1])[6:].decode()
            i += 2
            while i < len(lines) and lines[i].startswith(b'@@ '):
                m = re.match(rb'@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@', lines[i])
                old, add = int(m[2] or 1), int(m[4] or 1)
                body, i = [], i + 1
                while old > 0 or add > 0 or (i < len(lines) and lines[i].startswith(b'\\')):
                    line = lines[i]
                    i += 1
                    kind = line[:1] or b' '
                    if kind == b'\\':                       # no newline at the end of the file
                        body[-1] = (body[-1][0], body[-1][1], False)
                        continue
                    old -= kind in b' -'
                    add -= kind in b' +'
                    body.append((kind, line[1:], True))
                hunks.append((int(m[1]), body))
            out.append((path, new, hunks))
            continue
        i += 1
    return out


def patched(path, new, hunks, source):
    src = source.splitlines(keepends=True) if source else []
    end = b'\r\n' if src and src[0].endswith(b'\r\n') else b'\n'
    out, at = [], 0
    for first, body in hunks:
        start = max(first - 1, 0) if not new else 0
        if not any(k != b'+' for k, _, _ in body) and not new:
            start = first                                   # only additions: after that line
        out += src[at:start]
        at = start
        for kind, text, newline in body:
            if kind == b'+':
                out.append(bare(text) + (end if newline else b''))
                continue
            if at >= len(src) or bare(src[at]) != bare(text):
                sys.exit('%s, line %d: not the expected text' % (path, at + 1))
            if kind == b' ':
                out.append(src[at])
            at += 1
    return b''.join(out + src[at:])


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    results = {}
    for path, new, hunks in files(open(sys.argv[1], 'rb').read()):
        full = os.path.normpath(os.path.join(sys.argv[2], path))
        if not full.startswith(os.path.normpath(sys.argv[2]) + os.sep):
            sys.exit('outside the folder: ' + path)
        results[full] = patched(path, new, hunks, b'' if new else open(full, 'rb').read())
    if not results:
        sys.exit('nothing in that diff')
    for full, data in results.items():
        os.makedirs(os.path.dirname(full), exist_ok=True)
        open(full, 'wb').write(data)
    print('%d files changed' % len(results))


if __name__ == '__main__':
    main()
