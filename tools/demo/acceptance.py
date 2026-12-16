"""Offline view of the product acceptance ledger. Never modifies the checked-in results."""
import json
import re
import sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]
def rows(pattern,ident,n):
    doc=next((ROOT/'docs').glob(pattern))
    all_rows=[]
    text=doc.read_text()
    if n==8: text=text[text.index('## 2. 总表'):text.index('## 3. 硬件做不到')]
    for line in text.splitlines():
        if not re.match(r'^\| '+ident+r' ',line):
            continue
        cols=[x.strip().replace('`','') for x in line.strip(' |').split('|')]
        assert len(cols)==n,cols[0]
        all_rows.append(cols)
    return all_rows

cases=rows('06-*.md',r'[A-Z]+-\d\d',9)
features=rows('03-*.md',r'[A-S]\d\d',8)
assert len(cases)==277 and len(features)==247
data=json.dumps([cases,features],ensure_ascii=False).replace('<','\\u003c')
html="""<!DOCTYPE html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>PISEN Next · 验收记录</title>
<style>
*{box-sizing:border-box}body{margin:auto;width:min(94%,1040px);background:#f7f8f5;color:#1b1f1b;font:15px/1.72 -apple-system,BlinkMacSystemFont,"PingFang SC",sans-serif}
header{border-bottom:1.5px solid #121612;padding:24px 0 17px;font-size:19px;font-weight:700}
a{float:right;font-size:14px;color:#354037;text-underline-offset:4px}
h1{font-size:clamp(26px,4vw,44px);letter-spacing:-1px;line-height:1.25;margin:32px 0 10px}
p{color:#50584e;max-width:52em;margin:4px 0 16px}
button,select,input{font:inherit;border-radius:7px;padding:9px 13px;background:white;color:inherit;border:1px solid #c9d0c7;max-width:100%}
button{cursor:pointer}button[aria-pressed=true]{background:#1b211c;color:white;border-color:#1b211c}
#filters{display:flex;gap:8px;flex-wrap:wrap;margin-top:14px}
input{flex:1;min-width:150px}
#count{color:#994116;font-size:14px;font-weight:bold;margin:18px 0 12px}
summary{cursor:pointer;padding:16px 0;font-weight:600}
details{border-top:1px solid #ccd1c9}
details[open]{border-top:2px solid #f45423}
dl{display:grid;grid-template-columns:minmax(82px,12%) 1fr;gap:12px;margin:0 0 26px}
dt{color:#62685e}dd{margin:0;overflow-wrap:anywhere}
section{padding:14px 18px;background:#eceee8;margin:15px 0 22px;border-left:3px solid #f45423}
footer{padding:28px 0 50px;color:#60665b}
</style>
<header>PISEN Next &nbsp; / &nbsp; V3 <a href="PISEN-Next.html">打开交互回放 ↗</a></header>
<h1>产品验收记录</h1>
<p>按编号、功能或协议名查找验收条件。展开任一条，核对操作、两端预期和埋点。记录来自项目 03 与 06 文档，状态沿用原表。</p>
<section>137 条涉及实板，38 条涉及真实服务，部分用例同时要求两者。下方“没跑”表示整条用例尚未按原条件签收，部分步骤已有自动化测试证据。</section>
<div><button id="case">验收用例 277</button> <button id="feature">功能清单 247</button></div>
<div id="filters"><input aria-label="搜索" placeholder="输入待办、录音、call_put 或编号" type="search" id="query">
<select aria-label="验证层级" id="level"><option value="">全部层级</option><option value="V6">V6 实板</option><option value="V5">V5 真实服务</option><option value="V4">V4 官方仿真器</option><option value="V3">V3 固件构建</option><option value="V2">V2 双端联调</option><option value="V1">V1 单元测试</option></select>
<button id="clear">重置</button></div><div role="status" id="count"></div><div id="rows"></div>
<footer>2026.12.16 &nbsp; / &nbsp; 本机只读快照。正式验收时请将版本、设备、步骤、证据和日期写回项目验收文档。</footer>
<script>
const data=__DATA__, names=[['前提','操作','背夹','手机','云端与服务','验证层级','埋点','结果'],['原型','硬件条件','实现目标','接口','所需配置','未配置时','状态']];
const $=x=>document.getElementById(x);
let kind=0;
function make(tag,text){let e=document.createElement(tag);e.textContent=text;return e}
function paint(){
 $('case').setAttribute('aria-pressed',kind===0);$('feature').setAttribute('aria-pressed',kind===1);$('level').hidden=!!kind;
 const q=$('query').value.trim().toLowerCase(),l=$('level').value;
 const show=data[kind].filter(row=>(kind||!l||row[6].includes(l))&&row.join(' ').toLowerCase().includes(q));
 $('count').textContent='匹配 '+show.length+' 项 / 共 '+data[kind].length+' 项';
 $('rows').replaceChildren(...show.map(row=>{let box=document.createElement('details');
 box.append(make('summary',row[0]+'　·　'+row.at(-1)));let dl=document.createElement('dl');
 names[kind].forEach((key,i)=>dl.append(make('dt',key),make('dd',row[i+1])));box.append(dl);return box}));
}
$('query').oninput=paint;$('level').onchange=paint;
$('clear').onclick=()=>{$('query').value='';$('level').value='';paint()};
$('case').onclick=()=>{kind=0;paint()};$('feature').onclick=()=>{kind=1;paint()};paint();
</script></html>"""
Path(sys.argv[1]).write_text(html.replace('__DATA__',data))
