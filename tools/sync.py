#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""在 iCloud 仓库和本机开发目录之间搬源码（IDF 不能在带空格的路径里编）。

    tools/sync.py in    仓库 → ~/esp/pisen-next-src/pisen-next
    tools/sync.py out   ~/esp/pisen-next-src/pisen-next → 仓库（提交前用）

目标里多出来的文件会删掉，先加 -n 看一遍。编译产物、本机设置两边都不碰。
在开发目录里跑要先设 PN_REPO=<仓库>/嵌入式/pisen-next。

不用 rsync：磁盘紧的时候，iCloud 会把仓库里的文件收走，只留个名字。rsync 覆盖前要先读旧的，
一个个等它下载，能卡十几分钟。这里只比大小和时间，要换的直接换掉，从不读目标里的旧内容。
"""
import os, pathlib, shutil, sys

DIRS = {'build', 'managed_components', '.dart_tool', 'Pods', '.symlinks', 'ephemeral', '.gradle', '.kotlin',
        '__pycache__', 'node_modules', 'xcuserdata', '.idea', 'out'}
FILES = {'.DS_Store', 'sdkconfig', 'sdkconfig.old', '.flutter-plugins', '.flutter-plugins-dependencies', 'local.properties'}
TAILS = ('.pyc', '.xcuserstate', '.iml')

def walk(root):
    """相对路径 → 文件信息。软链接当成一个文件。"""
    got = {}
    for d, dirs, files in os.walk(root):
        for n in list(dirs):
            if n in DIRS:
                dirs.remove(n)
            elif os.path.islink(os.path.join(d, n)):
                dirs.remove(n); files.append(n)
        for n in files:
            if n in FILES or n.endswith(TAILS):
                continue
            p = os.path.join(d, n)
            got[os.path.relpath(p, root)] = os.lstat(p)
    return got

def main():
    way, dry = (sys.argv[1:2] or [''])[0], '-n' in sys.argv[2:]
    if way not in ('in', 'out'):
        sys.exit(__doc__)
    here = pathlib.Path(__file__).resolve().parent.parent
    dev = pathlib.Path.home() / 'esp/pisen-next-src/pisen-next'
    repo = pathlib.Path(os.environ['PN_REPO']) if os.environ.get('PN_REPO') else here
    if repo == dev:
        sys.exit('在开发目录里跑要先设 PN_REPO=<仓库>/嵌入式/pisen-next')
    src, dst = (repo, dev) if way == 'in' else (dev, repo)
    a, b = walk(src), walk(dst)
    if not a:
        sys.exit(f'{src} 是空的，不动目标')
    new = [p for p, s in a.items() if p not in b or (s.st_size, int(s.st_mtime)) != (b[p].st_size, int(b[p].st_mtime))]
    gone = [p for p in b if p not in a]
    for p in sorted(new):
        print('换' if p in b else '加', p)
        if dry:
            continue
        to = dst / p
        to.parent.mkdir(parents=True, exist_ok=True)
        tmp = to.with_name(to.name + '.sync')
        shutil.copy2(src / p, tmp, follow_symlinks=False)
        os.replace(tmp, to)
    for p in sorted(gone):
        print('删', p)
        if dry:
            continue
        (dst / p).unlink()
        for d in (dst / p).parents:
            if d == dst or any(d.iterdir()):
                break
            d.rmdir()
    print(f'{way}：加 {sum(p not in b for p in new)}，换 {sum(p in b for p in new)}，删 {len(gone)}' + ('（只看，没动）' if dry else ''))

if __name__ == '__main__':
    main()
