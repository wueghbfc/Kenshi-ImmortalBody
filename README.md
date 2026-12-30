# ImmortalBody（不灭之躯）

《Kenshi》（`v1.0.68` x64）自定义种族 Mod **「不灭之躯」** 及配套双模式原生 x64 机制插件。

- **不修改 `kenshi_x64.exe` 本体**：全部机制通过唯一特征码（AOB）内存挂钩实现，零 C++ 运行时依赖（`-fno-exceptions -fno-rtti`，无 `libc++` / `libunwind` 依赖）。
- **双模式加载**：支持作为独立 Ogre3D 插件（写入 `Plugins_x64.cfg`，零前置）或由 `RE_Kenshi` 自动加载。

## 种族特性（`ImmortalBody.mod`）

- 独立种族组 `不灭之躯` 与枢纽镇专属开局（`1000` 猫币，简陋衣物，不加入世界 NPC 刷新）。
- 纯绿洲人外观（男女皆可选），全部位基础生命值 `150`，极速自愈，不流血。
- 免疫酸雨、灼烧、毒气与沙尘暴四种恶劣天气；可生食生肉与腐肉。
- 兼容原版绿洲人对话与装备白名单（不修改原版文件）。

## 五大战斗机制与原生 HUD（`ImmortalBody.dll`）

1. **低血近战吸血**：主血量（头/胸/腹任一关键部位）低于 `50%` 时，未格挡的近战攻击获得 `50%` 吸血，按比例恢复至**全肢体**。
2. **远程伤害免疫**：免疫弩箭、鱼叉与炮台伤害（零扣血、零失血、不硬直、不消耗锁伤、不切换状态，但仍刷新「春」的 `10` 秒计时）。
3. **3 秒单部位锁伤**：任意单个肢体在连续 `3` 秒内受到的累计伤害不超过该部位有效最大生命值的 `30%`（例如 `150 HP` 最多承受 `45.0`）。
4. **【生】【恒】【春】受击轮转**（初始为「生」）：每次有效受击按顺序切换一次状态——
   - **生**：自身承受锁伤后的伤害，并向攻击者反弹等量伤害（护甲后、锁伤前）。
   - **恒**：完全免除本次伤害（不消耗 3 秒锁伤），并将护甲后伤害等量转化为**全肢体**生命恢复。
   - **春**：叠加 `1` 层无上限增益，每层每秒恢复全肢体 `5%` 最大生命值并提供 `+10%` 近战伤害；**任何受到的攻击**（含格挡、闪避导致挥空、远程免疫）都会刷新 `10` 秒计时（按游戏 `1` 倍速秒数计，`2` 倍速为现实 `5` 秒），超过 `10` 秒未受攻击后在后续 `10` 秒内线性削减至 `0`（即每秒削减总体增益的 `10%`）。
5. **三轮圆满蓄势一击**：每完成 `3` 次轮转（`9` 次有效受击），下一次未格挡的近战攻击伤害额外增加 `100%`（与「春」乘算），且造成的伤害 `100%` 恢复至全肢体（可与低血吸血叠加至 `150%`）。格挡或闪避**不消耗**充能。
6. **原生状态栏 HUD**：直接复用角色面板原本的 `"正常"` 文本框（`HealthText`），无需额外覆盖层或自定义 MyGUI 控件——三栏贴边固定宽度布局：**左边缘**以深色文字显示当前境界（`生`/`恒`/`春`，三轮满蓄紧挨右侧显示 `★`），**正中间**保留原版状态文字及颜色（如 `"正常"`、昏迷、濒死等），**右边缘**显示「春」层数（保留 `1` 位小数，二/三位数自动向中间收缩），鼠标悬停可查看完整中文详情。

## 安装方式（二选一）

- **零前置原版玩家（推荐）**：
  1. 下载 [Latest Release](https://github.com/wueghbfc/Kenshi-ImmortalBody/releases/latest) 中的 `ImmortalBody-v1.2.zip`。
  2. 将压缩包内的 `ImmortalBody/` 文件夹解压到 `<Kenshi>\mods\` 目录下。
  3. 双击运行 `mods\ImmortalBody\Install_Uninstall_Standalone.bat`，输入 `1` 安装（输入 `2` 可卸载；或手动将 `ImmortalBody.dll` 和 `ImmortalBody.ini` 复制到游戏根目录，并在 `Plugins_x64.cfg` 末尾添加一行 `Plugin=ImmortalBody`）。
  4. 启动 Kenshi 启动器，在 Mod 列表中勾选 `ImmortalBody.mod`。
- **已装 `RE_Kenshi` 的玩家**：将 `ImmortalBody/` 放入 `<Kenshi>\mods\` 并勾选 `ImmortalBody.mod` 即可。

## 配置项（`ImmortalBody.ini`）

编辑游戏根目录（或 Mod 目录）下的 `ImmortalBody.ini` 可开关插件/机制、调整参数及原生 HUD：
- `EnableHUD=1`：开关 `"正常"` 框内的原生 HUD（`0` 关闭）。
- `HUDWidthSpaces=38`：调整状态栏三栏贴边总宽度（`16..60`，单位为空格数）。
- `EnableLogging=1`：是否在游戏根目录生成 `ImmortalBody.log`。

## 可选战斗动作补丁（`optional/ImmortalBody_AnimPatch/`）

- 预编译的 `ImmortalBody_AnimPatch.mod` 已汇集以下常见 Mod 对绿洲人的战斗动作文件：`Power up battle by skill`、`More Combat Animation`、`Military craft`、`Great Anims Mod`、`AnimationOverhaul`。
- 若你使用其他动作 Mod 组合，可修改 `optional/ImmortalBody_AnimPatch/scripts/build_anim_patch.py` 中的 `GAME_ROOT` 路径并用 Python 3 运行，脚本会自动按你的 `data/mods.cfg` 加载顺序生成专属动作补丁。

## 从源码构建

- **编译插件**：运行 `src\build.bat`（使用 MSYS2 clang64 的 `clang++`，可按需修改脚本中的 `CXX` 路径）。
- **重新生成种族 Mod**：修改 `scripts\build_race_mod.py` 中的 `KENSHI_ROOT` 后使用 Python 3 标准库直接运行即可。

## 挂钩函数（`kenshi_x64.exe` v1.0.68）

| 函数 | VA | 作用 |
| :--- | :--- | :--- |
| `Character::hitBy` | `0x1404394f0` | 全近战受击刷新「春」计时、蓄势/春增伤与吸血/耗充能 |
| `Character::hitByHarpoon` | `0x140439c90` | 远程免疫与刷新「春」计时 |
| `MedicalSystem::applyHit` | `0x1406508d0` | 攻击者/远程上下文追踪与远程免疫纵深防御 |
| `MedicalSystem::applyDamage` | `0x14064f300` | 生/恒/春结算、3 秒单部位锁伤与「生」反伤 |
| `MedicalSystem::update` | `0x140652000` | 游戏时间推进、「春」回血与延迟线性衰减 |
| `MedicalSystem::getGUIData` | `0x14088a8f0` | 记录当前选中角色（供原生 HUD 读取） |
| `DatapanelGUI::setHealthText` | `0x140721960` | 复用原生 `"正常"` 框显示三栏贴边状态、原版状态文字、层数与悬停详情 |
| `CombatClass::addIncomingAttacker` | `0x14060bcf0` | 敌人发起近战攻击预警（即使武术闪避出框挥空也刷新「春」`10` 秒计时） |

开源协议：[MIT](LICENSE)。

---

## English

A custom race mod (**不灭之躯 / ImmortalBody**) and dual-mode native x64 mechanics plugin for *Kenshi* (`v1.0.68`).

- **Non-invasive memory hooks only**: Never modifies `kenshi_x64.exe` on disk. Compiled with `-fno-exceptions -fno-rtti` and zero C++ runtime dependencies (no `libc++` / `libunwind` imports).
- **Dual-mode loading**: Works standalone via Ogre3D's `Plugins_x64.cfg` (no `RE_Kenshi` required) or via `RE_Kenshi`.

### Race Traits (`ImmortalBody.mod`)

- Independent race group and solo Hub start (`1000` Cats, starter clothing, zero world NPC spawns).
- Pure Greenlander appearance (male & female), `150` base HP on all 7 body parts, rapid self-healing, `0` bleed rate.
- Immune to acid, burning, gas, and duststorms; can eat Raw Meat and Foul Raw Meat.
- Additive compatibility overrides for vanilla Greenlander dialogue and armor allowlists (vanilla files untouched).

### Mechanics & Native HUD (`ImmortalBody.dll`)

1. **Low-HP Melee Lifesteal**: When any vital part (head/chest/stomach) is below `50%` HP, unblocked melee hits heal **all limbs** by `50%` of actual dealt damage.
2. **Ranged Damage Immunity**: Negates crossbow, harpoon, and turret hits completely (zero HP/blood loss, no stagger, no 3s cap consumed, no state cycle) while still refreshing Spring's `10s` hold timer.
3. **3s Per-Limb 30% Damage Cap**: Caps trailing `3.0s` damage per limb at `30%` of effective max HP (`45.0` for `150 HP`).
4. **生 / 恒 / 春 Three-State Cycle** (starts at `生` / Sheng):
   - **生 (Sheng)**: Takes capped damage and reflects `100%` of post-armor (pre-cap) damage back to the attacker.
   - **恒 (Heng)**: Negates incoming damage completely (does not consume the 3s cap) and heals **all limbs** by `100%` of post-armor damage.
   - **春 (Chun)**: Gains `+1` uncapped stack; each stack heals all limbs by `5%` max HP/s and boosts melee damage by `+10%`. **Any incoming attack** (including blocked swings, dodged whiffs via `CombatClass::addIncomingAttacker`, and immune ranged hits) resets the `10s` hold timer (`1x` game-time seconds; `5s` real time at `2x` speed). After `10s` without being attacked, stacks decay linearly to `0` over the next `10s`.
5. **3-Cycle Empowered Strike**: Every `3` full cycles (`9` effective hits), the next unblocked melee hit deals `2.0x` pre-armor damage (multiplicative with Spring) and heals **all limbs** for `100%` of actual dealt damage (stacks additively with low-HP lifesteal to `150%`). Blocked/dodged swings preserve the charge.
6. **Native HealthText HUD**: Reuses Kenshi's native `"正常"` status box (`DatapanelGUI + 0x1c0`) as a pinned 3-column layout with zero extra overlays — **left edge** shows colored state (`生`/`恒`/`春`, plus `★` immediately beside it when empowered), **center** preserves the original vanilla status text and color (`"正常"`, KO, dying, etc.), **right edge** shows Spring stacks (`%.1f`, growing inward toward the center for 2-/3-digit counts), and hover displays a full Chinese tooltip.

### Installation (pick one)

- **Standalone (zero requirements, recommended)**:
  1. Download `ImmortalBody-v1.2.zip` from the [Latest Release](https://github.com/wueghbfc/Kenshi-ImmortalBody/releases/latest).
  2. Extract `ImmortalBody/` into `<Kenshi>\mods\`.
  3. Run `mods\ImmortalBody\Install_Uninstall_Standalone.bat` and enter `1` (`2` to uninstall), or manually copy `ImmortalBody.dll` + `ImmortalBody.ini` to the Kenshi root and append `Plugin=ImmortalBody` to `Plugins_x64.cfg`.
  4. Enable `ImmortalBody.mod` in the Kenshi launcher.
- **`RE_Kenshi` users**: Place `ImmortalBody/` in `<Kenshi>\mods\` and enable `ImmortalBody.mod`.

### Configuration (`ImmortalBody.ini`)

Edit `ImmortalBody.ini` to tune mechanics, toggle `EnableHUD=1`, adjust `HUDWidthSpaces=38` (`16..60`), or disable `EnableLogging=1`.

### Optional Animation Patch (`optional/ImmortalBody_AnimPatch/`)

The prebuilt `ImmortalBody_AnimPatch.mod` aggregates Greenlander combat animations from `Power up battle by skill`, `More Combat Animation`, `Military craft`, `Great Anims Mod`, and `AnimationOverhaul`. If you use a different animation mod list, edit `GAME_ROOT` in `optional/ImmortalBody_AnimPatch/scripts/build_anim_patch.py` and run it with Python 3 to generate a patch matching your own `data/mods.cfg`.

### Building from Source

- **Plugin**: Run `src\build.bat` (MSYS2 clang64 `clang++`; adjust `CXX` path as needed).
- **Race mod**: Adjust `KENSHI_ROOT` in `scripts\build_race_mod.py` and run with stdlib Python 3.

### License

[MIT](LICENSE)
