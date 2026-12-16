# 界面：怎么往里加页面

界面只认 `core/include/pn_model.h`（读）和 `pn_intent.h`（发）。数据从模型来，操作变成意图发回去，这里不放业务：
不算时间、不拼业务文案、不记「下一页是谁」。

```
include/pn_ui.h        对外接口，固定的，别改
src/pn_ui_int.h        写页面只用包含这一个
src/pn_theme.h         颜色、字样、间距、动画时长
src/pn_widgets.h       组件
src/pages/pg_*.c       29 页，一页一个文件。画好的：home、aod；其余是占位
src/overlays/ov_*.c    9 种弹层。画好的：card；其余是占位
src/w/*.c              组件的实现
tools/shot/scenes/*.c  截图场景
fonts/  icons/         字体成品、图标原图（SVG）
p4/                    P4 上怎么读字库
host/                  Mac 上编 LVGL 用的，宿主测试和模拟器也用它
```

## 1. 画一页

每一页的文件已经在了，里面是一行占位。**把整个文件换掉，符号名（`pn_pg_xxx`、`pn_ov_xxx`）不变**，别的地方都不用动。

```c
/* 设置。出处：调研 01 §1.4.14、r01/geo/settings.txt */
#include "../pn_ui_int.h"

typedef struct { lv_obj_t *title; pn_rows_t rows; } set_t;        /* 这一页自己的状态，框架分配并清零 */

static void create(pn_view_t *v)                                  /* 只建控件，一次 */
{
    set_t *s = v->st;
    s->title = pn_label(v->root, PN_T_T2_B, PN_C_T1);
    pn_rows_make(&s->rows, v->root, 96, PN_H - 96, PN_IN_NONE);
}

static void update(pn_view_t *v, uint32_t why)                    /* 数据变了就来。第一次紧跟着 create */
{
    set_t *s = v->st;
    const pn_list_vm_t *m = v->vm;
    if (why & PN_WHY_VM) {
        pn_set(s->title, m->title);
        pn_mid(s->title, PN_MARGIN, 58, -1);
        pn_rows_set(&s->rows, m->rows, m->n, 24, !(why & PN_WHY_FIRST));
    }
    if (why & PN_WHY_SYS) { /* 用到 pn_sys() 的才写：时钟、电量、连接 */ }
}

const pn_view_def_t pn_pg_settings = { .name = "settings", .flags = PN_VF_NAV, .st_size = sizeof(set_t), PN_VM(list),
    .create = create, .update = update };
```

- `v->root` 铺满全屏、透明：页面后面就是黑的屏幕，弹层后面是遮罩（框架管）。整页要别的底色才自己在最底下放一块 `pn_fill`。
- `v->vm` 是数据的副本，**到下一次 update 之前不变**，可以留指针；`pn_ui_update` 传进来的模型不行，它随时会变。
- 没有自己数据的页面，`vm_off`、`vm_size` 写 `PN_VM_NONE`。几页共用一份数据（`list`、`notice`）照样各写各的。
- 换页 = `page_seq` 变：旧的整个拆掉，新的从头建。同一页换内容只来 update，所以 update 要能把上一次的样子全部盖掉，
  包括「这次没有的东西要藏起来」。
- 控件和动画由框架删。`destroy` 只有自己开了定时器才写。
- 这几个函数都在图形库的任务里跑，已经拿着它的锁。核心线程只管把模型抄过来，中间隔着框架，页面碰不到它。
- 换页、弹层的进场动画框架按 `nav.trans` 做，页面不用管。弹层想自己做进场的加 `PN_VF_STILL`。
- **弹层在根上只放一个东西**（一般是 `pn_ovcard`）。框架发现只有一个就只动它，每帧只重画这张卡；放两个以上就得每帧重画整屏。

`flags`（`pn_ui_int.h` 里有完整说明）：普通页用 `PN_VF_NAV`（左缘返回、底边回主页、顶边控制中心、录音条）；
四个菜单页加 `PN_VF_TABBAR`；弹层一般写 0，遮罩要深一点的加 `PN_VF_AI_SCRIM`，操作和关机面板加 `PN_VF_S_SCRIM`。

## 2. 坐标

原型是 480×600，我们是 480×640，真屏是 768×1024。

- 代码里一律写 **480×640 的逻辑像素**。组件的参数就是逻辑像素；直接调 LVGL 的函数时外面套 `DP()`，反过来用 `LP()`。
- 原型里从顶上量的 y 照抄；从底下量的 y **加 40**；居中的加 20。每个控件在原型里的位置见
  `REF/notes/tmp/r01/geo/*.txt`（量好的），图在 `REF/notes/tmp/r01/img/*.png`。
- 左右 28 以内不许放图标、按钮、文字（`PN_MARGIN`），底色可以铺满。四角是圆的，角上别放东西。
- 能点的东西至少 60 高（`PN_TOUCH_MIN`）。字最小 18，原型里更小的一律提到 18。

## 3. 文字

| 要做的 | 用 |
|---|---|
| 一行，不限宽 | `pn_set(l, s)` |
| 定宽，最多 n 行，放不下加「…」 | `pn_set_w(l, s, DP(w), n)`，返回行数 |
| 同上，但标签缩到字那么宽 | `pn_set_fit(l, s, DP(w), n)` |
| 按中线放一行字 | `pn_mid(l, x, cy, -1 / 0 / 1)`：左贴、居中、右贴。放在 `pn_set` 之后 |
| 量宽度 | `pn_text_w(PN_T_BODY, s)`，返回**物理像素** |

- **不要用 `lv_label_set_text`**：LVGL 自己换行会把「，」「。」甩到行首，也不认被截断的半个汉字。
- 字样从 `pn_type_t` 里选，不要自己建字体：多一个字号就多一份字形缓存。而且 FreeType 解一个字要 16 KB 栈，
  P4 上只有图形库的绘制线程装得下，别的线程一碰就死机。量宽度不解字，查的是 `src/pn_adv.h` 那张表。
- 字库是国标 6763 字（粗体只有一级 3755 字，缺的自动用常规体补）。真没有的画成「〓」，表情直接不画，都不会出方框。
- **写死在代码里的字要在字库里**。`tools/host_test.sh ui` 会把 `ui/src`、`core/src` 和自检表里的字逐个查一遍，缺了会指名道姓；
  真要加，改 `tools/gen_fonts.py` 的 `PUNCT` 再生成一次。

## 4. 组件

全部在 `pn_widgets.h`，长什么样看 `parts_*` 那十几张截图。规律：`pn_xxx_make` / `pn_xxx` 建一次，`pn_xxx_set` 每次 update 都能调，
返回高度的就拿来往下摞（写法见 `overlays/ov_card.c`，从上到下摆完再 `pn_ovcard_fit` 收尾）。

- **发意图**：`pn_on_tap(obj, PN_IN_PRIMARY, 0, NULL)`。重复调是换成新的。按钮的按下效果、点不了的灰色都自带。
- **按钮** `pn_btn_vm_t.on`：真 = 能点，假 = 画成灰的、点了没反应。`label` 空 = 没有这颗钮。
- **列表**：行数可能多于一屏的用 `pn_rows_*`（直接喂 `pn_row_vm_t`）或 `pn_vlist`（自己的行）。它只建看得见的那几行，
  所以**行里不要存状态，`bind` 要把这一行的每一样都设一遍**。`pn_rows_set` 给的数组要一直有效，用 `v->vm` 里的。
- **点一行发什么**由行自己的 `arg` 定（约定写在 `pn_model.h`）：大于 0 去那一页，小于 0 直接发那条意图，0 才发 `pn_rows_make` 给的那个。
  开关行、滑条行固定发 `PN_IN_SET_TOGGLE`、`PN_IN_SET_VALUE`，滑条边拖边发。
- **进度、倒计时**是千分比，由核心算好给，界面不自己走表。
- **一直动的**（转圈、呼吸点、竖条、三个点、声波）藏起来会自己停，露出来接着动；「减少动态效果」开着时不动。不用自己管。

## 5. 手势

框架统一认，变成意图：左缘右划 `BACK`，底边上推 `HOME`，顶边下拉 `CC`，左右划 `TAB`。页面只管点击和滚动。

- 页面自己要跟手的上下拖动（主页面板那种）写 `drag` 回调，`BEGIN` 时返回 `PN_DRAG_MINE` 才归你。例子在 `pg_home.c`。
- **手指底下的东西换了内容**（比如卡片换成下一张），调一次 `pn_touch_cancel()`，免得松手点中新的那张。换页、换弹层框架已经做了。
- `touch_lock`（录音告知页那种）时什么都不发。

## 6. 截图

```
tools/shots.sh                  全部 → ~/esp/pisen-next-build/ui-shots/*.png，768×1024
tools/shots.sh settings_        只截名字以 settings_ 开头的
tools/shots.sh --list           有哪些场景
tools/shots.sh --soak 1000      地址检查版，连续切 1000 次页，涨一个字节就算不过
tools/shots.sh --asan           地址检查版截图
python3 tools/side.py 原型.png 我们的.png 输出.png     两张并排，原型的会放大到一样大
```

几个人同时截图，各自设 `PN_TAG=自己的名字`，编译目录就分开了；`PN_SHOTS=目录` 换输出位置。

加场景：在 `tools/shot/scenes/` 放一个自己的 `.c`，不用改别人的文件：

```c
#include "scene.h"
static void few(pn_model_t *m)                 /* 拿到的是一份像样的默认数据（host/stage_model.c），改成要的样子 */
{
    page(m, PN_PG_SETTINGS);
    SET(m->list.title, "设置");
    m->list.n = 2;
    SET(m->list.rows[0].title, "网络");
    m->list.rows[0].kind = PN_ROW_NAV;
    SET(m->list.rows[1].title, "减少动态效果");
    m->list.rows[1].kind = PN_ROW_SWITCH;
}
static void down(void) { stage_press(240, 500); stage_move(240, 200); stage_release(); stage_run(500); }
PN_SCENES({ "settings_few", few, NULL }, { "settings_scrolled", few, down })
```

第三项是画面停稳以后要做的动作，能按、能拖、能改模型（改完 `shot_update()`）。时间是自己拨的，每次截出来都一样。
**一页至少截：平常、空的、字最长的、每种特殊状态各一张。** 截完自己打开看，再用 `side.py` 和原型并排看。

## 7. 测试

`tools/host_test.sh ui`。加了页面不用加测试也会被查到：每一页、每一种弹层都会建、换数据、拆，查有没有漏内存、
有没有拿着过期的指针、不动的时候有没有动画空转、写死的字字库里有没有。有自己的手势或算法的再写一个 `host_tests/ui/test_xxx.c`。

`tools/p4/run.sh`：用 P4 的工具链编一遍，在官方仿真器里把所有场景跑一遍再和 Mac 的图比。改了字体、框架、内存相关的要跑，平时不用。

## 8. 坑

- `lv_obj_add_flag` / `remove_flag` 在 9.6 里作废了，编不过。用 `pn_show`、`lv_obj_set_clickable`、`lv_obj_set_scrollable`。
- 颜色用 `PN_C_*`，直接调 LVGL 的地方套 `pn_c()`，不要 `lv_color_hex`：屏是 RGB565，直接转深灰会发绿。
- 大面积的渐变和半透明都会出色带、也慢：半透明一整屏在 P4 上光算指令就要 11 ms，纯色不到 2 ms。能用纯色就用纯色；
  半透明的胶囊在 `pn_theme.h` 里有混好的颜色。
- 不要用 LVGL 的整体缩放、旋转、整块透明度（`opa_layered`）做动画：要另开一层画布，P4 上一帧要多拷 1.5 MB。平移和淡入可以。
- 不要在绘制回调里改控件。
- 加图标：SVG 放进 `icons/`，`pn_icon_t` **只能加在最后面**，再跑 `tools/gen_icons.py`。图标字库在单独的分区里，升级时可能比固件旧，
  插在中间会让旧字库整个错位。
- 字体、图标改了以后 `fonts/` 里的成品和 `src/pn_adv.h` 要一起提交：P4 编译时直接打包它们，表和字体对不上字距就全错
  （`tools/host_test.sh ui` 会拿每一个字去比）。
