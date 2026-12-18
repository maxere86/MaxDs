"""Pone al día los archivos de idioma (idiomas/*.txt) con los textos marcados en el código.

    py scripts/extraer_textos.py            actualiza todos los idiomas
    py scripts/extraer_textos.py --nuevo fr "Français"   crea idiomas/fr.txt

Busca T("..."), N("...") e I18n::tr("...") en app/. Cada línea del archivo de idioma es
    texto en español<TAB>traducción
Las traducciones que ya había se conservan; los textos nuevos se añaden vacíos (se verán en
español hasta que alguien los traduzca) y los que ya no se usan se quitan.
"""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
CALL = re.compile(r'(?<![\w.])(?:T|N|I18n::tr)\(\s*"')

def c_unescape(s):
    out, i = [], 0
    while i < len(s):
        if s[i] == '\\' and i + 1 < len(s):
            c = s[i + 1]
            out.append({'n': '\n', 't': '\t', '"': '"', '\\': '\\', "'": "'"}.get(c, '\\' + c))
            i += 2
        else:
            out.append(s[i]); i += 1
    return ''.join(out)

def file_escape(s):
    return s.replace('\\', '\\\\').replace('\n', '\\n').replace('\t', '\\t')

def file_unescape(s):
    return c_unescape(s)

def extract():
    keys = []
    for f in sorted(ROOT.glob('app/**/*.cpp')) + sorted(ROOT.glob('app/**/*.h')):
        src = f.read_text(encoding='utf-8')
        for m in CALL.finditer(src):
            i = m.end() - 1
            pieces = []
            while True:
                j = i + 1
                while src[j] != '"':
                    j += 2 if src[j] == '\\' else 1
                pieces.append(src[i + 1:j])
                rest = re.match(r'\s*"', src[j + 1:])
                if not rest:
                    break
                i = j + rest.end()
            text = c_unescape(''.join(pieces))
            if text not in keys:
                keys.append(text)
    return keys

def update(path, keys, name=None):
    header, old = [], {}
    if path.exists():
        for line in path.read_text(encoding='utf-8-sig').splitlines():
            if line.startswith('#'):
                header.append(line)
            elif '\t' in line:
                es, tr = line.split('\t', 1)
                old[file_unescape(es)] = tr
    if not header:
        header = [f'# nombre: {name or path.stem}',
                  '# Una línea por texto: español<TAB>traducción. Vacío = se queda en español.',
                  '# Se pone al día con: py scripts/extraer_textos.py']
    lines = header + [f'{file_escape(k)}\t{old.get(k, "")}' for k in keys]
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    missing = sum(1 for k in keys if not old.get(k))
    print(f'{path.name}: {len(keys)} textos, {missing} sin traducir')

if __name__ == '__main__':
    keys = extract()
    folder = ROOT / 'idiomas'
    folder.mkdir(exist_ok=True)
    if len(sys.argv) >= 3 and sys.argv[1] == '--nuevo':
        update(folder / f'{sys.argv[2]}.txt', keys, sys.argv[3] if len(sys.argv) > 3 else sys.argv[2])
    for f in sorted(folder.glob('*.txt')):
        update(f, keys)
