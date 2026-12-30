/* MainWindow.h - 主窗口（复刻 CMainFrame 的打开/保存/缩放/取色/ISP/分析）*/
#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QRect>
#include "core/itypes.h"

class ImageView;
class QLabel;
class QAction;
class QScrollArea;
class QToolBar;
class QSpinBox;
class QDoubleSpinBox;
class QComboBox;
class RawFormatDialog;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;                /* 释放 POD 图像缓冲（非 QObject 成员）*/
    bool loadRawFile(const QString &path);    /* 供命令行/拖拽共用 */
    bool loadImageFile(const QString &path);
    void openAnalysisDialog();                /* 供命令行 --analysis 自动打开 */

private slots:

private slots:
    void openRaw();          /* Open(raw) — 原菜单 32947 */
    void openImage();        /* Open — 常规图像（QImage 支持）*/
    void saveImage();        /* Save — BMP/PPM/RAW16 */
    void zoomIn();           /* 原菜单 32786 */
    void zoomOut();          /* 原菜单 32787 */
    void normalSize();       /* 原菜单 32788 Normal Viewing (1:1) */
    void fitToWindow();      /* 缩放到整幅可见（大图打开时自动调用）*/
    void runIsp();           /* ISP 流水线运行 */
    void showAnalysis();     /* 原菜单 32932 Histogram / 32946 Step Analysis */
    void showIspPanel();
    void onPixelHovered(int x, int y, int r, int g, int b);
    void displayLinear();           /* 显示映射复位：线性 0..满量程，gamma 1 */
    void displayAuto();             /* 显示映射：自动黑白电平（百分位）*/
    void displayItool();            /* 显示映射：原版 ImageTool 换算 g=(DN>>(位深-8))&0xFF */
    void scaleDisplayGain(double factor);   /* 显示增益 ×factor（+ / - 键）*/

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void applyZoom(double factor, const QPoint &anchorWidgetPos);
    void zoomToRect(const QRect &r);       /* 框选区域放大到铺满视口 */
    void updateViewFromRgb();
    void updateStatusInfo();
    void setupDisplayBar();                /* 显示映射工具栏 */
    void setDisplayMap(const ItDisplayMap &map, bool autoLevels);
    void syncDisplayControls();            /* m_disp → 控件 / 状态栏（不回触发）*/
    void updateZoomStatus();               /* 缩放比例：<1:1 时提示屏幕像素是多像素平均 */
    /* 工具栏控件值 → 显示映射 → 重绘。moved：0 = 黑电平被改，1 = 白电平被改，
     * 2 = 仅 gamma —— 黑白电平相交时据此决定哪一个让开 */
    void applyDisplayControls(int moved);

    ImageView *m_view;
    QScrollArea *m_scroll;
    QLabel    *m_statusPix;
    QLabel    *m_statusInfo;
    QLabel    *m_statusDisp;               /* 状态栏：当前显示映射 */
    QLabel    *m_statusZoom = nullptr;     /* 状态栏：缩放比例（<100% 橙色提示）*/

    QToolBar       *m_dispBar = nullptr;   /* 显示映射工具栏（仅 RAW 预览时可用）*/
    QSpinBox       *m_dispBlack = nullptr; /* 显示黑电平（DN）*/
    QSpinBox       *m_dispWhite = nullptr; /* 显示白电平（DN）*/
    QDoubleSpinBox *m_dispGamma = nullptr; /* 显示 gamma */
    QComboBox      *m_dispGain = nullptr;  /* 显示增益档 ×1..×128 / 自定义 */
    ItDisplayMap    m_disp{};              /* 当前显示映射 */
    bool            m_autoLevels = false;  /* 自动黑白电平：每次重跑按画面重算 */

    ItConfig    m_cfg;
    ItRawFormat m_fmt;
    ItImage     m_bayer{};    /* 16bit Bayer 平面（{} 零初始化，data=nullptr=未打开）*/
    ItImage     m_simBayer{}; /* 仿真裁剪缓冲（丢首行）*/
    ItRgb       m_rgb{};      /* 当前显示 RGB */
    QRect       m_roi;        /* 分析区域（空=全图）*/
    QAction    *m_runIspAct = nullptr;     /* View→Run ISP pipeline（可勾选）*/
    bool        m_runIsp = false;    /* 默认 false：RAW 逐像素原始预览，旁路 ISP */
    bool        m_fitMode = true;     /* 默认平铺：窗口/视口变化自动重算 */
    QString     m_fileName;

    QToolBar   *m_simBar;
    QSpinBox   *m_skipRows;   /* 仿真：丢弃首部行数 */
    QComboBox  *m_patCombo;   /* 仿真：显示用 pattern 重解析 */
    const ItImage *simulatedBayer();
};

#endif /* MAINWINDOW_H */
