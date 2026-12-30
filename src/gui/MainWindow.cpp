/* MainWindow.cpp - 主窗口实现 */
#include "MainWindow.h"
#include "ImageView.h"
#include "RawFormatDialog.h"
#include "IspPanelDialog.h"
#include "AnalysisDialog.h"
#include "core/raw_loader.h"
#include "core/isp_pipeline.h"
#include "core/imgio.h"
#include "core/bayer.h"

#include <QLabel>
#include <QStatusBar>
#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QFileDialog>
#include <QMessageBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QToolBar>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QSignalBlocker>
#include <QResizeEvent>
#include <QImage>
#include <QFileInfo>
#include <QSettings>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QUrl>
#include <cstring>
#include <cstdlib>
#include <functional>

namespace {
/* 滚动区：图像未铺满视口时，留白处的 Ctrl+滚轮同样缩放。
 * Qt 默认把到达视口的 Ctrl+滚轮当横向滚动；视图控件只覆盖图像范围，
 * 留白处的滚轮事件直接落到视口，须在这里拦截。 */
class ViewScrollArea : public QScrollArea {
public:
    std::function<void(const QPoint &vpPos, bool zoomIn)> ctrlWheel;
    /* (视口坐标, 是否放大) */

protected:
    bool viewportEvent(QEvent *e) override
    {
        if (e->type() == QEvent::Wheel && ctrlWheel) {
            auto *we = static_cast<QWheelEvent *>(e);
            if ((we->modifiers() & Qt::ControlModifier) &&
                we->angleDelta().y() != 0) {
                ctrlWheel(we->position().toPoint(), we->angleDelta().y() > 0);
                return true;        /* 已处理，不再交给滚动区 */
            }
        }
        return QScrollArea::viewportEvent(e);
    }
};
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("ImageTool Qt - Raw Viewer");
    setAcceptDrops(true);

    m_view = new ImageView;
    auto *scroll = new ViewScrollArea;
    scroll->ctrlWheel = [this](const QPoint &vpPos, bool zoomIn) {
        if (!m_view->hasImage())
            return;
        m_fitMode = false;
        /* applyZoom 取视图控件坐标 = 视口坐标 + 滚动条偏移 */
        applyZoom(zoomIn ? 1.25 : 0.8,
                  vpPos + QPoint(m_scroll->horizontalScrollBar()->value(),
                                 m_scroll->verticalScrollBar()->value()));
    };
    m_scroll = scroll;
    m_scroll->setWidget(m_view);
    m_scroll->setWidgetResizable(false);
    setCentralWidget(m_scroll);
    /* 缩放比例一变就刷新状态栏（所有改缩放的路径都经 ImageView::setZoom）*/
    connect(m_view, &ImageView::zoomChanged, this,
            [this](double) { updateZoomStatus(); });
    connect(m_view, &ImageView::zoomRequested, this,
            [this](double factor, const QPoint &pos) {
                m_fitMode = false;   /* 手动滚轮缩放退出平铺模式 */
                applyZoom(factor, pos);
            });
    connect(m_view, &ImageView::panRequested, this, [this](int dx, int dy) {
        m_scroll->horizontalScrollBar()->setValue(
            m_scroll->horizontalScrollBar()->value() + dx);
        m_scroll->verticalScrollBar()->setValue(
            m_scroll->verticalScrollBar()->value() + dy);
    });
    /* 图像在静止的光标下移动（滚轮/拖滚动条、右键拖动、框选跳转）时，光标下
     * 的像素变了：坐标与读数立即跟着变，不用等用户再动鼠标 */
    connect(m_scroll->horizontalScrollBar(), &QScrollBar::valueChanged,
            m_view, &ImageView::refreshHover);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged,
            m_view, &ImageView::refreshHover);

    m_statusPix  = new QLabel(this);
    m_statusInfo = new QLabel(this);
    statusBar()->addWidget(m_statusPix, 1);
    statusBar()->addPermanentWidget(m_statusInfo);
    /* 当前显示映射：原版换算 / 线性时说明换算式；拉开黑白电平后以橙色提示 */
    m_statusDisp = new QLabel(this);
    m_statusDisp->setToolTip(tr("How raw DN are converted to screen gray. "
                                "ImageTool = the original program's conversion, "
                                "gray = (DN >> (bits - 8)) & 0xFF. This is a "
                                "display conversion only - the raw data are "
                                "never modified."));
    statusBar()->addPermanentWidget(m_statusDisp);
    /* 当前缩放：低于 1:1 时屏幕像素是多个图像像素的平均，橙色提示 */
    m_statusZoom = new QLabel(this);
    statusBar()->addPermanentWidget(m_statusZoom);
    updateZoomStatus();
    /* 普通滚轮不再缩放，状态栏常驻操作入口提示 */
    statusBar()->addPermanentWidget(new QLabel(
        tr("Ctrl+Wheel: zoom at cursor | Right-drag: pan | "
           "Drag a box: zoom to region | +/-: display gain")));
    connect(m_view, &ImageView::pixelHovered,
            this, &MainWindow::onPixelHovered);
    /* 框选区域既作 SNR 掩码，也放大到刚好铺满视口 */
    connect(m_view, &ImageView::regionSelected, this,
            [this](const QRect &roi) { m_roi = roi; zoomToRect(roi); });

    /* ---- 菜单（对应原 IDR_MAINFRAME 菜单 + 自定义 RAW 项）---- */
    QMenu *mFile = menuBar()->addMenu(tr("&File"));
    mFile->addAction(tr("Open Image..."), QKeySequence::Open,
                     this, &MainWindow::openImage);
    QAction *openRawAct = mFile->addAction(tr("Open (&Raw)..."),
                                           this, &MainWindow::openRaw);
    openRawAct->setShortcut(QKeySequence("Ctrl+Shift+O"));
    mFile->addAction(tr("&Save As..."), QKeySequence::Save,
                     this, &MainWindow::saveImage);
    mFile->addSeparator();
    mFile->addAction(tr("E&xit"), QKeySequence::Quit,
                     this, &QWidget::close);

    QMenu *mView = menuBar()->addMenu(tr("&View"));
    mView->addAction(tr("Zoom &In"), QKeySequence::ZoomIn,
                     this, &MainWindow::zoomIn);
    mView->addAction(tr("Zoom &Out"), QKeySequence::ZoomOut,
                     this, &MainWindow::zoomOut);
    mView->addAction(tr("&Normal Viewing (1:1)"),
                     this, &MainWindow::normalSize);
    mView->addAction(tr("&Fit to Window"), QKeySequence("Ctrl+F"),
                     this, &MainWindow::fitToWindow);
    QAction *loupeAct = mView->addAction(tr("&Magnifier"));
    loupeAct->setCheckable(true);
    loupeAct->setChecked(true);
    connect(loupeAct, &QAction::toggled, m_view, &ImageView::setLoupeEnabled);
    /* 默认只看 RAW 最原始的状态：旁路 ISP，逐像素转灰度显示（不去马赛克、
     * 不滤波、不插值）。ISP 流水线须显式打开：本菜单项 / ISP→Run Pipeline /
     * 调整 ISP 参数后自动切换。 */
    m_runIspAct = mView->addAction(tr("Run ISP &pipeline"));
    m_runIspAct->setCheckable(true);
    m_runIspAct->setChecked(false);
    m_runIspAct->setToolTip(tr("Off: raw pixels shown as-is (grayscale). "
                               "On: run the ISP pipeline."));
    connect(m_runIspAct, &QAction::toggled, this, [this](bool on) {
        m_runIsp = on;
        runIsp();       /* 切换后立即以新模式重新处理 */
    });
    /* 显示增益快捷键：每档 2 倍（看暗部噪声用）。'-' 留给数值框输入，降档
     * 用 Alt+Down；'+'/'=' 数值框不需要输入，可直接作快捷键。 */
    QAction *gainUpAct = mView->addAction(tr("Display Gain &Up"), this,
                                          [this]() { scaleDisplayGain(2.0); });
    gainUpAct->setShortcuts({QKeySequence("+"), QKeySequence("="),
                             QKeySequence("Alt+Up")});
    QAction *gainDownAct = mView->addAction(tr("Display Gain &Down"), this,
                                            [this]() { scaleDisplayGain(0.5); });
    gainDownAct->setShortcut(QKeySequence("Alt+Down"));
    QAction *dispLinAct = mView->addAction(tr("Display &Linear"), this,
                                           &MainWindow::displayLinear);
    dispLinAct->setShortcut(QKeySequence("Alt+0"));
    QAction *dispItoolAct = mView->addAction(tr("Display ImageTool (&Original)"),
                                             this, &MainWindow::displayItool);
    dispItoolAct->setShortcut(QKeySequence("Alt+1"));
    QAction *dispAutoAct = mView->addAction(tr("Display Auto &Levels"), this,
                                            &MainWindow::displayAuto);
    dispAutoAct->setShortcut(QKeySequence("Alt+A"));

    /* ---- 仿真工具栏：丢首行 + pattern 重解析（sensor 调试高频场景）---- */
    m_simBar = addToolBar(tr("Simulate"));
    m_simBar->addWidget(new QLabel(tr(" 丢首行 ")));
    m_skipRows = new QSpinBox;
    m_skipRows->setRange(0, 255);
    m_skipRows->setFixedWidth(60);
    m_skipRows->setToolTip(tr("Simulate lost first N lines: drop N top "
                              "rows, then re-parse with the pattern"));
    connect(m_skipRows, &QSpinBox::valueChanged, this, [this](int) {
        m_roi = QRect();            /* 有效尺寸变化，区域失效 */
        m_view->clearSelection();
        runIsp();
    });
    m_simBar->addWidget(m_skipRows);

    m_simBar->addWidget(new QLabel(tr("   Pattern ")));
    m_patCombo = new QComboBox;
    m_patCombo->addItem(tr("File default"), -1);
    m_patCombo->addItem("RGGB", int(IT_PAT_RGGB));
    m_patCombo->addItem("GRBG", int(IT_PAT_GRBG));
    m_patCombo->addItem("GBRG", int(IT_PAT_GBRG));
    m_patCombo->addItem("BGGR", int(IT_PAT_BGGR));
    connect(m_patCombo, &QComboBox::currentIndexChanged, this,
            [this](int) { runIsp(); });
    m_simBar->addWidget(m_patCombo);

    /* ---- 显示映射工具栏：只改 DN→屏幕灰阶的换算，不动数据 ----
     * 默认档是原版换算 ImageTool（原程序加载时固定的 g = (DN>>(位深-8))&0xFF，
     * 暗部噪声原样可见）；另可切线性 0..满量程，或拉开黑白电平 / 提高显示增益。 */
    setupDisplayBar();

    QMenu *mIsp = menuBar()->addMenu(tr("&ISP"));
    mIsp->addAction(tr("&Parameters..."), this, &MainWindow::showIspPanel);
    mIsp->addAction(tr("&Run Pipeline"), QKeySequence("F5"), this, [this]() {
        if (m_runIsp)
            runIsp();
        else
            m_runIspAct->setChecked(true);    /* toggled → runIsp() */
    });

    QMenu *mAn = menuBar()->addMenu(tr("Analysis"));
    mAn->addAction(tr("&Histogram / SNR..."), QKeySequence("F7"),
                   this, &MainWindow::showAnalysis);

    it_config_default(&m_cfg);
    m_fmt.bits    = IT_BITS_10;
    m_fmt.order   = IT_BYTEORDER_LH;
    m_fmt.width   = 0;
    m_fmt.height  = 0;
    m_fmt.pattern = IT_PAT_RGGB;

    /* 记忆上次会话的 RAW 格式（对应原程序注册表持久化 OPEN_DIR 的思路）*/
    QSettings s;
    m_fmt.bits    = (ItBitDepth)s.value("rawformat/bits",
                                        int(IT_BITS_10)).toInt();
    m_fmt.order   = (ItByteOrder)s.value("rawformat/order",
                                         int(IT_BYTEORDER_LH)).toInt();
    m_fmt.width   = s.value("rawformat/width", 0).toInt();
    m_fmt.height  = s.value("rawformat/height", 0).toInt();
    m_fmt.pattern = (ItBayerPattern)s.value("rawformat/pattern",
                                            int(IT_PAT_RGGB)).toInt();
    m_fmt.dummy_rows = s.value("rawformat/dummy_rows", 0).toInt();
    m_fmt.dummy_cols = s.value("rawformat/dummy_cols", 0).toInt();
    m_fmt.special    = s.value("rawformat/special", 0).toInt() ? 1 : 0;
    if (!it_bits_valid(m_fmt.bits))
        m_fmt.bits = IT_BITS_10;
    if (m_fmt.pattern < IT_PAT_RGGB || m_fmt.pattern > IT_PAT_BGGR)
        m_fmt.pattern = IT_PAT_RGGB;
    if (m_fmt.dummy_rows < 0) m_fmt.dummy_rows = 0;
    if (m_fmt.dummy_cols < 0) m_fmt.dummy_cols = 0;
    syncDisplayControls();
}

/* POD 图像缓冲不是 QObject，析构时须显式释放（否则消毒器在退出时报泄漏）*/
MainWindow::~MainWindow()
{
    it_image_free(&m_bayer);
    it_image_free(&m_simBayer);
    it_rgb_free(&m_rgb);
}

/* ---------- 打开 RAW ---------- */
void MainWindow::openRaw()
{
    QSettings s;
    QString path = QFileDialog::getOpenFileName(
        this, tr("Open file"), s.value("open/lastDir").toString(),
        tr("RAW files (*.raw *.byr *.dat *.sraw);;All files (*.*)"));
    if (!path.isEmpty())
        loadRawFile(path);
}

/* 菜单与拖拽共用的 RAW 加载路径 */
bool MainWindow::loadRawFile(const QString &path)
{
    ItRawFormat fmt = m_fmt;
    fmt.width = 0;      /* 触发尺寸推断 */
    fmt.height = 0;
    ItStatus st = it_raw_guess_format(path.toLocal8Bit().constData(), &fmt);
    if (st != IT_OK && st != IT_E_SIZE) {
        QMessageBox::warning(this, tr("File Open Error"),
                             it_status_str(st));
        return false;
    }
    if (fmt.width <= 0) {
        /* 文件长度对不上已知分辨率：沿用上次输入的宽度作为起点（原先此时
         * 记忆的宽高被清零丢弃，只能从默认 640 重输），高度由对话框按文件
         * 长度自动推算 */
        fmt.width  = m_fmt.width;
        fmt.height = m_fmt.height;
    }

    const bool ascii = path.endsWith(".dat", Qt::CaseInsensitive);
    /* 把文件长度交给对话框：按位深与宽度自动推算高度（文本 .dat 不适用）*/
    RawFormatDialog dlg(fmt, ascii ? 0 : QFileInfo(path).size(), this);
    if (dlg.exec() != QDialog::Accepted)
        return false;
    dlg.applyToFormat();

    ItImage img;
    st = it_raw_load(path.toLocal8Bit().constData(), &fmt, ascii ? 1 : 0, &img);
    if (st != IT_OK) {
        QMessageBox::warning(this, tr("File Open Error"), it_status_str(st));
        return false;
    }

    it_image_free(&m_bayer);
    m_bayer    = img;
    m_fmt      = fmt;
    m_fileName = QFileInfo(path).fileName();
    m_cfg.pat_sel = fmt.pattern;
    m_roi = QRect();
    m_view->clearSelection();

    QSettings s;
    s.setValue("open/lastDir", QFileInfo(path).absolutePath());
    s.setValue("rawformat/bits",    int(m_fmt.bits));
    s.setValue("rawformat/order",   int(m_fmt.order));
    s.setValue("rawformat/width",   m_fmt.width);
    s.setValue("rawformat/height",  m_fmt.height);
    s.setValue("rawformat/pattern", int(m_fmt.pattern));
    s.setValue("rawformat/dummy_rows", m_fmt.dummy_rows);
    s.setValue("rawformat/dummy_cols", m_fmt.dummy_cols);
    s.setValue("rawformat/special",    m_fmt.special);

    /* 显示映射按上次会话的模式起算：默认原版换算（原程序加载时固定的
     * g = (DN >>(位深-8)) & 0xFF），也可线性 / 自动黑白电平；gamma 记忆；
     * 绝对黑白电平不跨图沿用——每幅图的黑电平不同 */
    const bool useItool = s.value("display/itool", true).toBool();
    m_autoLevels = s.value("display/autoLevels", false).toBool() && !useItool;
    if (useItool)
        it_display_itool(&m_bayer, &m_disp);
    else
        it_display_linear(&m_bayer, &m_disp);
    const double gam = s.value("display/gamma", 1.0).toDouble();
    m_disp.gamma = (gam >= 0.1 && gam <= 5.0) ? gam : 1.0;
    s.setValue("display/itool", useItool);           /* 首次打开也要落盘 */
    s.setValue("display/autoLevels", m_autoLevels);

    updateStatusInfo();
    runIsp();
    /* 原程序不做整幅缩放：RAW 以 1:1 打开并停在左上角，每个原始像素都上屏。
     * 铺满窗口时一个屏幕像素要代表多个原始像素（合并后不再是逐像素原图），
     * 需要时手动 Fit to Window。 */
    m_fitMode = false;
    m_view->setZoom(1.0);
    m_scroll->horizontalScrollBar()->setValue(0);
    m_scroll->verticalScrollBar()->setValue(0);
    return true;
}

/* ---------- 打开常规图像 ---------- */
void MainWindow::openImage()
{
    QSettings s;
    QString path = QFileDialog::getOpenFileName(
        this, tr("Open file"), s.value("open/lastDir").toString(),
        tr("Images (*.bmp *.jpg *.jpeg *.png *.tif *.tiff *.gif);;All files (*.*)"));
    if (!path.isEmpty())
        loadImageFile(path);
}

/* 菜单与拖拽共用的常规图像加载路径 */
bool MainWindow::loadImageFile(const QString &path)
{
    QImage img(path);
    if (img.isNull()) {
        QMessageBox::warning(this, tr("File Open Error"),
                             tr("Unsupported image file"));
        return false;
    }
    it_rgb_free(&m_rgb);
    QImage conv = img.convertToFormat(QImage::Format_RGB888);
    m_rgb.width  = conv.width();
    m_rgb.height = conv.height();
    m_rgb.data   = (uint8_t *)malloc(size_t(conv.width()) * conv.height() * 3);
    if (!m_rgb.data) {
        QMessageBox::warning(this, tr("File Open Error"), "out of memory");
        return false;
    }
    memcpy(m_rgb.data, conv.constBits(), size_t(conv.width()) * conv.height() * 3);
    m_fileName = QFileInfo(path).fileName();
    it_image_free(&m_bayer);
    m_roi = QRect();
    m_view->clearSelection();
    m_dispBar->setEnabled(false);           /* 显示映射只作用于 RAW 预览 */
    m_statusDisp->setText(tr("Display: source image"));
    m_statusDisp->setStyleSheet(QString());
    QSettings s;
    s.setValue("open/lastDir", QFileInfo(path).absolutePath());
    updateStatusInfo();
    updateViewFromRgb();
    fitToWindow();
    return true;
}

/* ---------- 拖拽打开 ---------- */
void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    if (urls.isEmpty())
        return;
    const QString path = urls.first().toLocalFile();
    if (path.isEmpty())
        return;
    if (path.endsWith(".raw", Qt::CaseInsensitive) ||
        path.endsWith(".byr", Qt::CaseInsensitive) ||
        path.endsWith(".dat", Qt::CaseInsensitive) ||
        path.endsWith(".sraw", Qt::CaseInsensitive))
        loadRawFile(path);
    else
        loadImageFile(path);
    event->acceptProposedAction();
}

/* ---------- 保存 ---------- */
void MainWindow::saveImage()
{
    if (!m_rgb.data) {
        QMessageBox::information(this, tr("Save file"), tr("No image"));
        return;
    }
    QString path = QFileDialog::getSaveFileName(
        this, tr("Save file"), QString(),
        tr("Bmp files (*.bmp);;Raw files (*.raw);;PPM (*.ppm)"));
    if (path.isEmpty())
        return;
    if (path.endsWith(".raw", Qt::CaseInsensitive) && !m_bayer.data) {
        QMessageBox::information(this, tr("Save file"),
                                 tr("RAW saving requires a RAW source "
                                    "(open a .raw file first)"));
        return;
    }
    QByteArray p8 = path.toLocal8Bit();
    ItStatus st;
    if (path.endsWith(".bmp", Qt::CaseInsensitive))
        st = it_bmp_write(p8.constData(), &m_rgb);
    else if (path.endsWith(".ppm", Qt::CaseInsensitive))
        st = it_ppm_rgb_write(p8.constData(), &m_rgb);
    else
        st = it_raw16_write(p8.constData(), &m_bayer);
    if (st != IT_OK)
        QMessageBox::warning(this, tr("Save file"), it_status_str(st));
}

/* ---------- 缩放（anchor 为控件坐标锚点；视口外则取视口中心）---------- */
void MainWindow::applyZoom(double factor, const QPoint &anchorWidgetPos)
{
    double oldZoom = m_view->zoom();
    double newZoom = oldZoom * factor;
    if (newZoom < 0.05) newZoom = 0.05;
    if (newZoom > 40.0) newZoom = 40.0;
    if (newZoom == oldZoom)
        return;

    /* 锚点：ImageView 控件坐标（图像坐标 = 控件坐标 ÷ 缩放）。滚动后控件
     * 坐标 ≠ 视口坐标，须减去滚动条偏移才能判断是否在视口内、以及换算缩放后
     * 的滚动位置。调用方传 (-1,-1) 或锚点落在视口外时取视口中心。 */
    QSize vp = m_scroll->viewport()->size();
    QPoint scroll(m_scroll->horizontalScrollBar()->value(),
                  m_scroll->verticalScrollBar()->value());
    QPoint anchorV = anchorWidgetPos - scroll;        /* 视口坐标 */
    QPoint anchorW = anchorWidgetPos;                 /* 控件坐标 */
    if (anchorW.x() < 0 || anchorW.y() < 0 ||
        anchorV.x() < 0 || anchorV.y() < 0 ||
        anchorV.x() > vp.width() || anchorV.y() > vp.height()) {
        anchorV = QPoint(vp.width() / 2, vp.height() / 2);
        anchorW = anchorV + scroll;
    }

    /* 锚点处的图像坐标在缩放前后都落在同一视口位置（滚动位置四舍五入，
     * 截断会在缩小时引入最大 1 像素的锚点漂移）*/
    m_view->setZoom(newZoom);
    m_scroll->horizontalScrollBar()->setValue(
        qRound(anchorW.x() / oldZoom * newZoom - anchorV.x()));
    m_scroll->verticalScrollBar()->setValue(
        qRound(anchorW.y() / oldZoom * newZoom - anchorV.y()));
}

/* 框选放大：把图像坐标矩形放大到刚好铺满视口（四周留边，框线可见）；
     * 受缩放上下限约束后仍小于视口时居中。同时退出平铺模式。 */
void MainWindow::zoomToRect(const QRect &r)
{
    if (r.width() < 1 || r.height() < 1)
        return;
    const int M = 8;                                /* 留边像素 */
    QSize vp = m_scroll->viewport()->size() - QSize(2 * M, 2 * M);
    if (vp.width() < 1 || vp.height() < 1)
        vp = m_scroll->viewport()->size();
    double z = qMin(double(vp.width()) / r.width(),
                    double(vp.height()) / r.height());
    if (z < 0.05) z = 0.05;
    if (z > 40.0) z = 40.0;
    m_fitMode = false;
    m_view->setZoom(z);

    int x = int(r.x() * z) - M;
    int y = int(r.y() * z) - M;
    if (r.width() * z < vp.width())
        x -= int((vp.width() - r.width() * z) / 2);
    if (r.height() * z < vp.height())
        y -= int((vp.height() - r.height() * z) / 2);
    m_scroll->horizontalScrollBar()->setValue(x);
    m_scroll->verticalScrollBar()->setValue(y);
}

void MainWindow::zoomIn()    { m_fitMode = false; applyZoom(1.25, QPoint(-1, -1)); }
void MainWindow::zoomOut()   { m_fitMode = false; applyZoom(0.8,  QPoint(-1, -1)); }
void MainWindow::normalSize(){ m_fitMode = false; applyZoom(1.0 / m_view->zoom(), QPoint(-1, -1)); }

/* 平铺模式：视口尺寸变化时自动重算（窗口缩放/最大化跟随）*/
void MainWindow::resizeEvent(QResizeEvent *event)
{
    if (m_fitMode)
        fitToWindow();
    QMainWindow::resizeEvent(event);
}

void MainWindow::fitToWindow()
{
    if (!m_rgb.data)
        return;
    m_fitMode = true;
    QSize vp = m_scroll->viewport()->size();
    double z = qMin(double(vp.width()) / m_rgb.width,
                    double(vp.height()) / m_rgb.height);
    if (z >= 1.0)
        z = 1.0;             /* 小图保持 1:1，不放大糊化 */
    applyZoom(z / m_view->zoom(), QPoint(-1, -1));
}

/* ---------- ISP ---------- */
void MainWindow::showIspPanel()
{
    IspPanelDialog dlg(m_cfg, this);
    if (dlg.exec() == QDialog::Accepted) {
        dlg.applyToConfig();
        /* 调了参数自然要看效果：切到 ISP 输出（已打开则直接重跑）*/
        if (m_runIsp)
            runIsp();
        else
            m_runIspAct->setChecked(true);
    }
}

/* 仿真路径：丢首行裁剪 + 显示用 pattern 重解析 */
const ItImage *MainWindow::simulatedBayer()
{
    it_image_free(&m_simBayer);
    int skip = m_skipRows->value();
    if (skip > 0 && m_bayer.height > skip) {
        if (it_image_crop(&m_bayer, skip, 0, m_bayer.width,
                          m_bayer.height - skip,
                          &m_simBayer) == IT_OK)
            return &m_simBayer;
    }
    return &m_bayer;                    /* 无仿真：原始平面 */
}

void MainWindow::runIsp()
{
    if (!m_bayer.data)
        return;                         /* 无图时静默返回（仿真控件触发）*/
    const ItImage *src = simulatedBayer();

    ItConfig cfg = m_cfg;               /* pattern 重解析仅作用于显示 */
    int pat = m_patCombo->currentData().toInt();
    if (pat >= 0)
        cfg.pat_sel = (ItBayerPattern)pat;

    it_rgb_free(&m_rgb);
    /* 默认旁路：RAW 逐像素按显示映射转 8bit 灰度（默认原版换算
     * g = (DN>>(位深-8))&0xFF），不做去马赛克与任何 ISP 处理；
     * 勾选流水线后才走 it_isp_run */
    ItDisplayMap map = m_disp;
    if (m_autoLevels)
        it_display_auto_levels(src, 0.1, 99.9, &map);  /* 自动档随画面重算 */
    ItStatus st = m_runIsp
        ? it_isp_run(src, &cfg, 1, &m_rgb)
        : it_isp_preview(src, &map, &m_rgb);
    if (st != IT_OK) {
        QMessageBox::warning(this, tr("ISP"), it_status_str(st));
        return;
    }
    m_disp = map;
    updateStatusInfo();
    syncDisplayControls();
    updateViewFromRgb();
}

/* ---------- 显示映射（只改 DN→屏幕灰阶的换算，数据不动）---------- */
void MainWindow::setupDisplayBar()
{
    m_dispBar = addToolBar(tr("Display mapping"));
    const QString tip = tr("Display mapping: how raw DN are converted to screen "
                           "gray. The raw data themselves are never modified.");
    auto label = [this, &tip](const QString &text, const QString &what) {
        QLabel *lb = new QLabel(text);
        lb->setToolTip(what.isEmpty() ? tip : what);
        m_dispBar->addWidget(lb);
    };

    label(tr("  Display  "), QString());
    label(tr(" Black "), tr("Display black level in DN: pixels at or below "
                            "this value are shown as black"));
    m_dispBlack = new QSpinBox;
    m_dispBlack->setRange(0, 65535);
    m_dispBlack->setKeyboardTracking(false);     /* 回车/失焦才生效，不逐键重绘 */
    m_dispBlack->setToolTip(tip);
    m_dispBar->addWidget(m_dispBlack);
    label(tr(" DN   White "), tr("Display white level in DN: pixels at or "
                                  "above this value are shown as white"));
    m_dispWhite = new QSpinBox;
    m_dispWhite->setRange(1, 65535);
    m_dispWhite->setKeyboardTracking(false);
    m_dispWhite->setToolTip(tip);
    m_dispBar->addWidget(m_dispWhite);
    label(tr(" DN   Gamma "), tr("Display gamma (1.0 = linear)"));
    m_dispGamma = new QDoubleSpinBox;
    m_dispGamma->setRange(0.1, 5.0);
    m_dispGamma->setDecimals(2);
    m_dispGamma->setSingleStep(0.1);
    m_dispGamma->setKeyboardTracking(false);
    m_dispGamma->setToolTip(tip);
    m_dispBar->addWidget(m_dispGamma);
    label(tr("   Gain "), tr("Display gain relative to the linear full range "
                             "(x16 means 1 DN is about 1 gray level at 12bit)"));
    m_dispGain = new QComboBox;
    for (int g = 1; g <= 128; g *= 2)
        m_dispGain->addItem(QString("×%1").arg(g), g);
    m_dispGain->addItem(tr("custom"), 0);
    m_dispGain->setToolTip(tip);
    m_dispBar->addWidget(m_dispGain);

    m_dispBar->addSeparator();
    /* 默认档：与原程序加载时的换算完全一致，暗部噪声出现的位置和原版相同 */
    QAction *itoolAct = m_dispBar->addAction(tr("ImageTool"));
    itoolAct->setToolTip(tr("Same conversion as the original ImageTool0_360R: "
                            "gray = (DN >> (bits - 8)) & 0xFF. No stretch, "
                            "no gamma."));
    connect(itoolAct, &QAction::triggered, this, &MainWindow::displayItool);
    QAction *autoAct = m_dispBar->addAction(tr("Auto"));
    autoAct->setToolTip(tr("Auto levels: black and white level are taken from "
                           "the 0.1% / 99.9% percentiles of this image"));
    connect(autoAct, &QAction::triggered, this, &MainWindow::displayAuto);
    QAction *linAct = m_dispBar->addAction(tr("Linear"));
    linAct->setToolTip(tr("Reset the display mapping: linear 0..full scale, "
                          "gamma 1.0"));
    connect(linAct, &QAction::triggered, this, &MainWindow::displayLinear);

    connect(m_dispBlack, qOverload<int>(&QSpinBox::valueChanged),
            this, [this](int) { applyDisplayControls(0); });
    connect(m_dispWhite, qOverload<int>(&QSpinBox::valueChanged),
            this, [this](int) { applyDisplayControls(1); });
    connect(m_dispGamma, qOverload<double>(&QDoubleSpinBox::valueChanged),
            this, [this](double) { applyDisplayControls(2); });
    connect(m_dispGain, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int idx) {
        const int g = m_dispGain->itemData(idx).toInt();
        if (g <= 0 || !m_bayer.data)
            return;                       /* "custom"：只读显示，不响应 */
        ItDisplayMap map = m_disp;        /* 增益档是拉伸映射：离开原版换算 */
        map.kind = IT_DISP_STRETCH;
        const long fs = m_bayer.full_scale;
        long range = (fs + g / 2) / g;    /* 白电平 = 黑电平 + 满量程 / 增益 */
        if (range < 1) range = 1;
        map.white = int(qMin<long>(fs, (long)map.black + range));
        if (map.white <= map.black)
            map.black = map.white - 1;
        setDisplayMap(map, false);
    });
    m_dispBar->setEnabled(false);         /* 打开 RAW 前不可用 */
}

/* 控件值 → 显示映射（用户手改黑白电平 / gamma 即退出自动档与原版换算）*/
void MainWindow::applyDisplayControls(int moved)
{
    if (!m_bayer.data)
        return;
    const int fs = m_bayer.full_scale;
    ItDisplayMap map = m_disp;
    map.kind = IT_DISP_STRETCH;
    map.black = qBound(0, m_dispBlack->value(), fs - 1);
    map.white = qBound(1, m_dispWhite->value(), fs);
    if (map.white <= map.black) {
        /* 黑白电平相交：被改的那一个保持，另一个让开 1 DN（按发起变化的
         * 控件判定，不依赖焦点——键入后回车 / 箭头按钮 / 外部 setValue 均成立）*/
        if (moved == 0)
            map.white = map.black + 1;             /* 黑电平上移 → 白电平跟随 */
        else
            map.black = map.white - 1;              /* 白电平下移 → 黑电平跟随 */
    }
    map.gamma = m_dispGamma->value();
    setDisplayMap(map, false);
}

/* 统一入口：钳制 → 写入 m_disp（并记忆模式）→ 按新映射重绘。
 * runIsp() 末尾会 syncDisplayControls() 回填控件与状态栏。 */
void MainWindow::setDisplayMap(const ItDisplayMap &map, bool autoLevels)
{
    if (!m_bayer.data)
        return;
    const int fs = m_bayer.full_scale;
    ItDisplayMap m = map;
    m.black = qBound(0, m.black, fs - 1);
    m.white = qBound(m.black + 1, m.white, fs);
    m.gamma = qBound(0.1, m.gamma, 5.0);
    const bool changed = (m.black != m_disp.black || m.white != m_disp.white ||
                          m.gamma != m_disp.gamma || m.kind != m_disp.kind ||
                          autoLevels != m_autoLevels);
    m_disp = m;
    m_autoLevels = autoLevels;
    QSettings s;
    s.setValue("display/autoLevels", m_autoLevels);
    s.setValue("display/itool", m_disp.kind == IT_DISP_ITOOL);
    s.setValue("display/gamma", m_disp.gamma);
    if (changed)
        runIsp();
    else
        syncDisplayControls();
}

void MainWindow::displayLinear()
{
    if (!m_bayer.data)
        return;
    ItDisplayMap map;
    it_display_linear(&m_bayer, &map);
    setDisplayMap(map, false);
}

void MainWindow::displayAuto()
{
    if (!m_bayer.data)
        return;
    ItDisplayMap map = m_disp;           /* gamma 沿用；黑白电平由 runIsp 重算 */
    map.kind = IT_DISP_STRETCH;          /* 自动档是拉伸映射，离开原版换算 */
    setDisplayMap(map, true);
}

/* 原版换算：与原程序加载时的 g = (DN >>(位深-8)) & 0xFF 完全一致 */
void MainWindow::displayItool()
{
    if (!m_bayer.data)
        return;
    ItDisplayMap map;
    it_display_itool(&m_bayer, &map);
    setDisplayMap(map, false);
}

/* 显示增益 ×factor：保持黑电平，白电平向黑电平收拢（范围至少 1 DN）*/
void MainWindow::scaleDisplayGain(double factor)
{
    if (!m_bayer.data || !(factor > 0.0))
        return;
    ItDisplayMap map = m_disp;
    map.kind = IT_DISP_STRETCH;          /* 增益是拉伸映射，离开原版换算 */
    long range = qRound((m_disp.white - m_disp.black) / factor);
    if (range < 1) range = 1;
    map.white = int(qMin<long>((long)m_bayer.full_scale,
                               (long)map.black + range));
    if (map.white <= map.black)
        map.black = map.white - 1;
    setDisplayMap(map, false);
}

/* m_disp → 工具栏控件与状态栏（信号已屏蔽，不会回触发 applyDisplayControls）*/
void MainWindow::syncDisplayControls()
{
    const bool rawView = m_bayer.data && !m_runIsp;
    m_dispBar->setEnabled(rawView);
    if (!rawView) {
        m_statusDisp->setText(m_bayer.data ? tr("Display: ISP output")
                                           : tr("Display: -"));
        m_statusDisp->setStyleSheet(QString());
        return;
    }
    const int fs = m_bayer.full_scale;
    const QSignalBlocker b1(m_dispBlack), b2(m_dispWhite),
                         b3(m_dispGamma), b4(m_dispGain);
    m_dispBlack->setRange(0, fs - 1);
    m_dispWhite->setRange(1, fs);
    m_dispBlack->setValue(m_disp.black);
    m_dispWhite->setValue(m_disp.white);
    m_dispGamma->setValue(m_disp.gamma);

    const double gain = double(fs) / (m_disp.white - m_disp.black);
    int idx = m_dispGain->count() - 1;           /* 对不上档位 → custom */
    for (int i = 0; i < m_dispGain->count() - 1; i++) {
        if (qAbs(m_dispGain->itemData(i).toDouble() / gain - 1.0) < 0.03) {
            idx = i;
            break;
        }
    }
    m_dispGain->setCurrentIndex(idx);

    const bool itool = (m_disp.kind == IT_DISP_ITOOL);
    const bool linear = !itool && m_disp.black == 0 && m_disp.white == fs &&
                        m_disp.gamma == 1.0;
    if (itool) {
        m_statusDisp->setText(tr("Display: ImageTool original  gray = (DN >> %1) & 0xFF")
                              .arg(it_display_itool_shift(&m_bayer)));
    } else if (linear) {
        m_statusDisp->setText(tr("Display: linear 0..%1").arg(fs));
    } else {
        QString text = tr("Display: %1  %2..%3  gain ×%4")
                           .arg(m_autoLevels ? tr("auto levels") : tr("stretch"))
                           .arg(m_disp.black).arg(m_disp.white)
                           .arg(gain, 0, 'f', 1);
        if (m_disp.gamma != 1.0)
            text += QString("  γ%1").arg(m_disp.gamma, 0, 'f', 2);
        m_statusDisp->setText(text);
    }
    /* 非线性映射用橙色提醒：屏幕灰阶不再正比于 DN，数值以 Raw DN 读数为准 */
    m_statusDisp->setStyleSheet(linear ? QString()
                                       : "QLabel { color: #b25000; font-weight: bold; }");
}

/* ---------- 分析 ---------- */
void MainWindow::showAnalysis()
{
    if (!m_rgb.data) {
        QMessageBox::information(this, tr("Analysis"), tr("No image"));
        return;
    }
    QImage img(m_rgb.width, m_rgb.height, QImage::Format_RGB888);
    for (int y = 0; y < m_rgb.height; y++)
        memcpy(img.scanLine(y), m_rgb.data + (long)y * m_rgb.width * 3,
               size_t(m_rgb.width) * 3);
    AnalysisDialog dlg;
    dlg.analyze(img, m_fileName, m_roi,
                m_bayer.data ? &m_bayer : nullptr, m_fmt.bits);
    dlg.exec();
}

/* ---------- 取色状态栏（复刻 " I : %d, RGBA : %d, %d, %d, %d"）---------- */
void MainWindow::onPixelHovered(int x, int y, int r, int g, int b)
{
    m_statusPix->setText(tr(" I : %1, RGBA : %2, %3, %4, %5")
                             .arg(x).arg(r).arg(g).arg(b).arg(255));
    if (m_bayer.data) {
        /* 原始 DN：8bit 显示放不下 10~16bit 的精度，读数才是未处理的原值。
         * (x,y) 是仿真裁剪后的显示坐标，需加回丢弃的首行数。 */
        int ry = y + m_skipRows->value();
        if (x < m_bayer.width && ry < m_bayer.height) {
            m_statusPix->setText(m_statusPix->text() + tr("   Raw : %1")
                .arg(m_bayer.data[(long)ry * m_bayer.width + x]));
        }
    }
    const char *pat = it_bayer_pattern_name(m_cfg.pat_sel);
    m_view->setBayerPixelText(m_bayer.data != nullptr, x, y, pat);
}

/* ---------- 内部 ---------- */
/* 缩放比例提示：低于 1:1 时屏幕像素是多个图像像素的平均，橙色提醒回 1:1 */
void MainWindow::updateZoomStatus()
{
    if (!m_rgb.data) {
        m_statusZoom->setText(QString());
        m_statusZoom->setStyleSheet(QString());
        return;
    }
    const bool small = m_view->zoom() < 0.999;
    m_statusZoom->setText(tr("Zoom %1%").arg(qRound(m_view->zoom() * 100.0)));
    m_statusZoom->setToolTip(small
        ? tr("Below 100% one screen pixel averages several image pixels. "
             "Switch to 1:1 (View > Normal Viewing) to see every raw pixel.")
        : tr("Zoom level. 100% = one image pixel per screen pixel."));
    m_statusZoom->setStyleSheet(small
        ? QStringLiteral("QLabel { color: #b25000; font-weight: bold; }")
        : QString());
}

void MainWindow::updateViewFromRgb()
{
    updateZoomStatus();
    if (!m_rgb.data)
        return;
    QImage img(m_rgb.width, m_rgb.height, QImage::Format_RGB888);
    for (int y = 0; y < m_rgb.height; y++)
        memcpy(img.scanLine(y), m_rgb.data + (long)y * m_rgb.width * 3,
               size_t(m_rgb.width) * 3);
    /* RAW 来源：任何缩放都用最近邻显示，不做插值（看最原始的像素）*/
    m_view->setPixelExact(m_bayer.data != nullptr);
    m_view->setRgbImage(img);
}

void MainWindow::updateStatusInfo()
{
    int w = m_rgb.width, h = m_rgb.height;
    if (m_bayer.data) {                 /* RAW 模式显示仿真后的有效尺寸 */
        w = m_bayer.width;
        h = m_bayer.height - m_skipRows->value();
        if (h < 1) h = 1;
    }
    if (w <= 0)
        return;
    /* 复刻 0x4362a0 的信息行格式 */
    m_statusInfo->setText(tr("Width x Height   : %1 x %2")
                              .arg(w).arg(h));
}
