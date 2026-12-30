# ImageTool-Qt — Raw 图查看工具（逆向复刻版）

对 `ImageTool0_360R.exe`（三星 System LSI ImageTool v0.360，2004-2006）的
行为级复刻：**C 语言核心 + Qt Widgets 界面壳**，无死代码、无死参数、全模块化。

## 功能（对应原程序）

| 功能 | 原程序出处 | 复刻实现 |
|---|---|---|
| 打开 RAW（.raw/.byr/.dat/.sraw） | Open(raw) 菜单 + Raw Format 对话框 | `core/raw_loader.c` + `gui/RawFormatDialog` |
| 位深 8/10/12/14/16（9~16bit 为 2 字节容器取低 N 位）、字节序 LH/HL、**byr 特殊排列**（低字节×4 + 高字节，原版 Order 组的 byr 复选框）、已知分辨率推断、按文件长度自动推算高度 | DIALOG 182 / .data 内置表 | `raw_loader.c` + `gui/RawFormatDialog` |
| Bayer 排列 RGGB/GRBG/GBRG/BGGR | PAT_SEL 参数 | `core/bayer.c` |
| ISP 流水线（钳位→白平衡→Shading→BPR→GRGB→二级增益→矩阵→Gamma→Y） | 0x404d20 驱动 + ~200 个 ISP_P1 参数 | `core/isp_pipeline.c` + `gui/IspPanelDialog`（默认不运行，View → Run ISP pipeline 打开） |
| 阶段调试转储（00_d_clamp_out…12_shade_y） | 0x40d110（P2 ASCII PPM / raw） | `isp_pipeline.c` 内置 dump |
| 直方图 / Mean / Std / SNR / 摘要导出 | 0x4338b0 hist_summary.txt | `core/analysis.c` + `gui/AnalysisDialog` |
| CSV 统计导出（替代 Excel OLE） | 0x44a220 Excel 自动化 | `core/analysis.c` `it_stat_write_csv` |
| Ctrl+滚轮以光标为锚缩放 / 1:1 / 右键拖动平移 / 像素取色（Bayer_%s of %s / RGBA / 原始 DN） | 0x427470 | `gui/ImageView` |
| 拖拽打开文件（按扩展名分流 RAW/图像） | — | `gui/MainWindow` drag&drop |
| known size 下拉（内置传感器尺寸表） | .data 内置分辨率表 | `gui/RawFormatDialog` |
| **RAW 原始预览（默认）**：逐像素转灰度，不去马赛克、不跑 ISP；以 1:1 打开，放大不插值；需要时再打开 ISP 流水线 | 原预览路径 | `gui/MainWindow` + `core/isp_pipeline.h` `it_isp_preview` |
| **显示映射**：默认 **ImageTool**（与原版加载时完全一致的换算 `gray = (DN >> (位深-8)) & 0xFF`）；另有黑电平 / 白电平 / Gamma / 增益档 ×1~×128、Auto（0.1%/99.9% 百分位）、Linear。只改 DN→灰阶的换算，数据不动。快捷键 `Alt+1` / `Alt+0` / `Alt+A` / `+` `=` `Alt+↑` / `Alt+↓` | 原程序加载时固定 `(byte)(v >> (位深-8))`（见模块文档 §2.3） | `core/itypes.h` `ItDisplayMap` + `core/isp_pipeline.h` `it_display_*` + `gui/MainWindow` 工具栏 |
| **缩小显示 = 面积平均**：缩放低于 100% 时每个原始像素都按覆盖比例参与（四舍五入），不抽点、无假花纹；状态栏显示缩放比并提示 | — | `gui/ImageView` |
| 悬停放大镜（15×15 最近邻 ×10，可开关）与 `Bayer_xx of (x, y)` 坐标文字：贴可见区域边缘，图像比窗口大时也看得见；缩放 / 滚动后光标下的坐标与读数立即刷新 | — | `gui/ImageView` |
| 仿真：丢首行 N 行重解析 | sensor 断流调试场景 | `core/itypes.h` `it_image_crop` + `gui/MainWindow` 工具栏 |
| 仿真：按任意 pattern 重解析 | PAT_SEL 错配调试 | `gui/MainWindow` 工具栏 |
| 框选区域 SNR 掩码（框选后放大到该区域） | DIALOG 178 区域选择 | `gui/ImageView` + `core/analysis.c` |
| RGB 前置滤波（绿中值 + Sigma 边缘保持） | rgb_prefilter 阶段 | `core/isp_pipeline.c` |
| BPR 半径级联确认（3×3→15×15） | BPR_TH1/3/5/7 | `core/isp_pipeline.c` |
| RAW dummy 行/列中心裁剪 | 1288×1032 等带 dummy 输出 | `core/raw_loader.c` |
| 记忆上次目录与 RAW 格式（QSettings） | 注册表 OPEN_DIR 持久化思路 | `gui/MainWindow` |
| INI 参数保存/加载（原 ISP_P1 节参数名） | 0x40f2d0 参数注册表 | `core/it_persist.c` |
| BMP/PPM/RAW16 保存 | Supported Files 过滤器 | `core/imgio.c` |

模块说明与逆向证据详见 **[docs/模块流程文档.md](docs/模块流程文档.md)**。

> **要和原版 ImageTool 看到一样的画面**：打开 RAW 时把 Raw Format 对话框里的参数选成和
> 原版一样——这张 12bit 暗图在原版里是 **12 bit + LH + 勾选 `byr`**。`byr` 让两字节按
> "低字节×4 + 高字节"组合，再 `>> 4`，屏幕灰度每 4 DN 变一级（普通 12bit 是每 16 DN
> 一级），黑区的噪点才显示得出来。实测这张图：默认档 1:1 的画面与从运行中的原版进程
> 转储出的图像逐像素一致（0 / 8,294,400 不同）。普通 12bit 不勾 `byr` 时，暗部 DN 256~271
> 只落在灰度 16/17 两档，肉眼是一片平的——这是数据本身在此换算下的样子，不是数据丢了
> （取色读数始终是原始值）。RAW 默认 1:1 打开（和原版一样）；缩小时每个原始像素按覆盖
> 比例参与平均，状态栏会提示当前不是逐像素显示。

## 构建

依赖：CMake ≥ 3.16、Qt 5.15+/6.x（Widgets）、C11/C++17 编译器。

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build        # 核心库端到端冒烟测试
./build/ImageToolQt           # 运行
```

### 交叉编译 Windows 单文件 exe（WSL Ubuntu，静态 Qt）

```bash
# 依赖：apt install mingw-w64 cmake；Qt 静态交叉构建于 /opt/qt6-mingw
#（host moc/rcc 用系统 Qt 的 /usr/lib/qt6/libexec，版本须与交叉 Qt 一致）
cmake -B build-win   -DCMAKE_TOOLCHAIN_FILE=toolchains/mingw64-cross.cmake   -DQt6_DIR=/opt/qt6-mingw/lib/cmake/Qt6   -DCMAKE_PROGRAM_PATH=/usr/lib/qt6/libexec   -DCMAKE_BUILD_TYPE=Release
cmake --build build-win --target ImageToolQt it_smoke_test -j
x86_64-w64-mingw32-strip build-win/ImageToolQt.exe
(cd build-win && ./it_smoke_test.exe)     # 经 WSL interop 在 Windows 上跑冒烟测试
```

产物 `build-win/ImageToolQt.exe`：**单文件 ~20MB**，静态链接 Qt 与 MinGW
运行库（`-static` + GUI 子系统），仅依赖 Windows 系统 DLL，无需任何部署。

## 目录结构

```
ImageTool-Qt/
├── CMakeLists.txt
├── docs/模块流程文档.md        # 逆向结论 + 模块流程 + 地址对照表
├── src/
│   ├── core/                  # 纯 C 核心（不依赖 Qt）
│   │   ├── itypes.[ch]        # 类型 / 配置 / 默认值
│   │   ├── raw_loader.[ch]    # RAW/Bayer 文件加载
│   │   ├── bayer.[ch]         # Bayer → RGB 解马赛克
│   │   ├── isp_pipeline.[ch]  # ISP 流水线（含阶段转储）
│   │   ├── analysis.[ch]      # 统计 / SNR
│   │   ├── it_persist.[ch]    # ISP 参数 INI 保存/加载（原 ISP_P1）
│   │   └── imgio.[ch]         # BMP / PPM / RAW16 写出
│   └── gui/                   # Qt 壳（仅事件与展示）
│       ├── main.cpp
│       ├── MainWindow.[ch]    # 菜单 / 状态栏 / 流程编排
│       ├── ImageView.[ch]     # 缩放视图 + 取色
│       ├── RawFormatDialog.[ch]
│       ├── IspPanelDialog.[ch]
│       └── AnalysisDialog.[ch]
└── tools/smoke_test.c         # 核心库端到端测试
```

## 设计原则

- **核心/GUI 分离**：全部算法在纯 C 的 `itcore` 静态库里，可单独测试
  （`it_smoke_test`）；Qt 层不参与像素运算。
- **无死代码**：每个函数、每个参数都有实际消费方；测试中的调用一律用
  `expect()/require()` 显式检查（避免 assert 在 Release 下被编译掉）。
- **逆向保真**：阶段顺序、定点语义（CISGAIN Q5、增益 Q8）、转储文件名、
  统计摘要格式、取色文本均与原程序一致；有意差异（MDI→单窗口、
  Excel OLE→CSV 等）在文档 §3.4 中列明。
