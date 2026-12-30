/* ImageView.cpp - 缩放视图实现 */
#include "ImageView.h"
#include <QPainter>
#include <QMouseEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
/* 面积平均缩小：目标像素 = 它覆盖的源像素按覆盖比例的加权平均（边缘的小数
 * 覆盖也算），水平、垂直各做一遍，最后四舍五入。每个源像素都参与，不抽点、
 * 不产生假花纹。Qt 自带的缩小是向下取整——暗部（均值不到 1 个灰阶）缩小时
 * 会整片被压成 0，噪声又看不见了，所以这里自己算。 */
QImage areaAverageDownscale(const QImage &src, const QSize &dstSize)
{
    const int W = src.width(), H = src.height();
    const int w = dstSize.width(), h = dstSize.height();
    if (W <= 0 || H <= 0 || w <= 0 || h <= 0)
        return QImage();
    const QImage rgb = (src.format() == QImage::Format_RGB32)
                           ? src : src.convertToFormat(QImage::Format_RGB32);

    /* 一维面积权重：目标格 o 覆盖源区间 [a, e) = [o*s, min((o+1)*s, n))，拆成
     * 首像素下标 *x0、未被覆盖的头部 *frac0（a = *x0 + *frac0）与末尾坐标 *frac1
     * （整数 s 时即 [*x0, *frac1) 内每个像素权重 1）*/
    auto span = [](double s, int o, int n, int *x0, double *frac0, double *frac1) {
        const double a = o * s;
        *x0 = int(a);
        *frac0 = a - *x0;
        *frac1 = std::min((o + 1) * s, double(n));
    };

    /* 水平 W -> w，结果按 3 通道存成浮点 */
    std::vector<float> mid((size_t)w * H * 3);
    const double sx = double(W) / w;
    for (int y = 0; y < H; y++) {
        const QRgb *row = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int ox = 0; ox < w; ox++) {
            int x0; double f0, f1;
            span(sx, ox, W, &x0, &f0, &f1);
            double r = 0.0, g = 0.0, b = 0.0;
            for (int x = x0; x < W && x < f1; x++) {
                double wt = std::min(double(x + 1), f1) - std::max(double(x), x0 + f0);
                if (wt <= 0.0)
                    continue;
                r += wt * qRed(row[x]);
                g += wt * qGreen(row[x]);
                b += wt * qBlue(row[x]);
            }
            float *o = &mid[((size_t)y * w + ox) * 3];
            o[0] = float(r / (f1 - x0 - f0));
            o[1] = float(g / (f1 - x0 - f0));
            o[2] = float(b / (f1 - x0 - f0));
        }
    }

    /* 垂直 H -> h，四舍五入到 8bit */
    QImage dst(w, h, QImage::Format_RGB32);
    const double sy = double(H) / h;
    for (int oy = 0; oy < h; oy++) {
        int y0; double f0, f1;
        span(sy, oy, H, &y0, &f0, &f1);
        QRgb *out = reinterpret_cast<QRgb *>(dst.scanLine(oy));
        const double cover = f1 - y0 - f0;
        for (int x = 0; x < w; x++) {
            double r = 0.0, g = 0.0, b = 0.0;
            for (int y = y0; y < H && y < f1; y++) {
                double wt = std::min(double(y + 1), f1) - std::max(double(y), y0 + f0);
                if (wt <= 0.0)
                    continue;
                const float *p = &mid[((size_t)y * w + x) * 3];
                r += wt * p[0];
                g += wt * p[1];
                b += wt * p[2];
            }
            auto rnd = [cover](double v) {
                int iv = int(v / cover + 0.5);
                return std::min(std::max(iv, 0), 255);
            };
            out[x] = qRgb(rnd(r), rnd(g), rnd(b));
        }
    }
    return dst;
}
} // namespace

ImageView::ImageView(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setMinimumSize(320, 240);
}

void ImageView::setRgbImage(const QImage &img)
{
    m_image = img;
    m_scaled = QImage();  /* 源图变了：缩小用的缓存失效 */
    m_lastHoverX = -1;      /* 新图像：节流锚点失效，强制下次移动取色 */
    m_selRect = QRect();
    resize(sizeHint());     /* 滚动区 widgetResizable=false：须自扩尺寸 */
    update();
}

void ImageView::setBayerPixelText(bool valid, int x, int y,
                                  const QString &patternName)
{
    /* 复刻原程序取色文本：Bayer_<pattern> of <x>,<y> */
    m_hasBayerText = valid;
    if (valid)
        m_bayerText = QString("Bayer_%1 of (%2, %3)")
                          .arg(patternName).arg(x).arg(y);
    update();
}

void ImageView::setZoom(double factor)
{
    if (factor <= 0.0)
        return;
    m_zoom = factor;
    m_scaled = QImage();    /* 缩放比变了：缩小缓存失效 */
    resize(sizeHint());     /* 与 setRgbImage 同理：尺寸随缩放变化 */
    update();
    emit zoomChanged(m_zoom);
    refreshHover();         /* 光标下已是另一个像素（滚动条随后调整时会再刷新）*/
}

void ImageView::clearSelection()
{
    m_selRect = QRect();
    m_selecting = false;
    update();
}

QPointF ImageView::toImageCoord(const QPoint &widgetPos) const
{
    if (m_image.isNull() || m_zoom <= 0.0)
        return QPointF(-1, -1);
    return QPointF(widgetPos.x() / m_zoom, widgetPos.y() / m_zoom);
}

void ImageView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    if (m_image.isNull())
        return;         /* 无图：不填充，透出滚动区背景，启动即均匀空白 */
    p.fillRect(rect(), QColor(40, 40, 40));
    if (m_zoom < 1.0) {
        /* 缩小时一个屏幕像素代表多个图像像素：先让每个图像像素都参与（面积
         * 平均，四舍五入），再 1:1 贴到屏幕。最近邻抽点会丢掉孤立亮点、把亮区
         * 纹理抽成假花纹；直接用画布变换的"平滑"也仍是隔点取样。结果按缩放比
         * 缓存。 */
        if (m_scaled.isNull())
            m_scaled = areaAverageDownscale(m_image, sizeHint());
        p.drawImage(0, 0, m_scaled);
    } else {
        /* 放大：RAW 原始预览逐像素最近邻（屏幕 1 像素就是图像 1 像素，不把
         * 噪声抹平）；普通图像才插值。 */
        p.setRenderHint(QPainter::SmoothPixmapTransform, !m_pixelExact);
        p.scale(m_zoom, m_zoom);
        p.drawImage(0, 0, m_image);
    }
    p.resetTransform();

    /* 框选叠加层（把图像坐标 ROI 映射回控件坐标绘制）*/
    if (!m_selRect.isNull()) {
        QPen pen(Qt::cyan, 1, Qt::DashLine);
        p.setPen(pen);
        p.setBrush(QColor(0, 255, 255, 30));
        p.drawRect(int(m_selRect.x() * m_zoom), int(m_selRect.y() * m_zoom),
                   int(m_selRect.width() * m_zoom),
                   int(m_selRect.height() * m_zoom));
    }

    /* 叠加层贴"可见区域"的边，不贴控件自身的边：放大后（或 4K 图按 1:1 打开）
     * 控件比视口大，贴控件边会画到视口外面，坐标文字和放大镜就看不见了 */
    const QRect vis = visibleRect();
    if (m_hasBayerText && !vis.isEmpty()) {
        p.setPen(Qt::yellow);
        const QString txt = p.fontMetrics().elidedText(
            m_bayerText, Qt::ElideRight, vis.width() - 16);
        p.drawText(vis.left() + 8, vis.bottom() - 8, txt);
    }

    /* 放大镜：光标处 15x15 像素以最近邻放大到 150x150，可见区域右上角显示 */
    if (m_loupeEnabled && m_cursorInside && !m_image.isNull() && !vis.isEmpty()) {
        QPointF ip = toImageCoord(m_cursorPos);
        int cx = int(ip.x()), cy = int(ip.y());
        if (cx >= 0 && cy >= 0 && cx < m_image.width() && cy < m_image.height()) {
            const int SRC = 15, DST = 150;
            QRect src = QRect(cx - SRC / 2, cy - SRC / 2, SRC, SRC)
                            .intersected(m_image.rect());   /* 边缘钳位 */
            QRect dst(vis.right() - DST - 7, vis.top() + 8, DST, DST);
            p.setRenderHint(QPainter::SmoothPixmapTransform, false);
            p.drawImage(dst, m_image, src);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.setPen(Qt::white);
            p.drawRect(dst);
            p.setPen(QColor(255, 255, 255, 140));
            p.drawLine(dst.center().x(), dst.top(),
                       dst.center().x(), dst.bottom());
            p.drawLine(dst.left(), dst.center().y(),
                       dst.right(), dst.center().y());
        }
    }
}

void ImageView::mouseMoveEvent(QMouseEvent *event)
{
    m_cursorPos = event->pos();
    m_cursorGlobal = event->globalPosition().toPoint();
    m_cursorInside = true;
    if (m_panning) {                /* 右键拖动：位移量转交滚动条 */
        QPoint d = event->pos() - m_panLast;
        m_panLast = event->pos();
        if (!d.isNull())
            emit panRequested(-d.x(), -d.y());
        return;
    }
    hoverAt(event->pos());
    QWidget::mouseMoveEvent(event);
}

void ImageView::hoverAt(const QPoint &pos)
{
    QPointF ip = toImageCoord(pos);
    int x = int(ip.x()), y = int(ip.y());
    if (m_image.isNull() || x < 0 || y < 0 ||
        x >= m_image.width() || y >= m_image.height())
        return;
    if (m_selecting) {
        m_selRect = QRect(m_selStartImg, QPoint(x, y)).normalized();
        update();
    }
    /* 节流：同像素内移动时取色文本与放大镜内容不变，跳过重绘 */
    bool samePixel = (x == m_lastHoverX && y == m_lastHoverY);
    m_lastHoverX = x;
    m_lastHoverY = y;
    if (samePixel && !m_selecting)
        return;
    QColor c = m_image.pixelColor(x, y);
    emit pixelHovered(x, y, c.red(), c.green(), c.blue());
    update();       /* 放大镜跟随光标 */
}

/* 滚动、缩放之后光标没动，但控件在光标下移动了：按上次的全局坐标重新取色
 * （放大镜取图也用重算后的控件坐标）*/
void ImageView::refreshHover()
{
    if (!m_cursorInside || m_image.isNull())
        return;
    m_cursorPos = mapFromGlobal(m_cursorGlobal);
    hoverAt(m_cursorPos);
}

/* 视口里露出来的那一块（控件坐标）。控件比视口小时就是整个控件。 */
QRect ImageView::visibleRect() const
{
    const QWidget *vp = parentWidget();      /* 滚动区的视口 */
    if (!vp)
        return rect();
    return QRect(mapFromParent(QPoint(0, 0)), vp->size()).intersected(rect());
}

void ImageView::leaveEvent(QEvent *event)
{
    m_cursorInside = false;
    update();
    QWidget::leaveEvent(event);
}

void ImageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton && m_panning) {
        m_panning = false;
        unsetCursor();
        return;
    }
    if (event->button() == Qt::LeftButton && m_selecting) {
        m_selecting = false;
        if (m_selRect.width() < 2 || m_selRect.height() < 2) {
            /* 微小位移视为单击取色 */
            m_selRect = QRect();
            emit pixelClicked(m_selStartImg.x(), m_selStartImg.y());
        } else {
            emit regionSelected(m_selRect);
        }
        update();
    }
    QWidget::mouseReleaseEvent(event);
}

void ImageView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {     /* 右键拖动平移 */
        m_panning = true;
        m_panLast = event->pos();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (event->button() == Qt::LeftButton && !m_image.isNull()) {
        QPointF ip = toImageCoord(event->pos());
        int x = int(ip.x()), y = int(ip.y());
        if (x >= 0 && y >= 0 && x < m_image.width() && y < m_image.height()) {
            m_selecting = true;
            m_selStartImg = QPoint(x, y);
            m_selRect = QRect();
            update();
        }
    }
    QWidget::mousePressEvent(event);
}

void ImageView::wheelEvent(QWheelEvent *event)
{
    /* 仅 Ctrl+滚轮缩放（触控板捏合同样映射为 Ctrl+滚轮）；普通滚轮放行给
     * 滚动区做页面滚动。缩放锚点归 MainWindow（拥有滚动区）：请求信号携带
     * 光标位置。 */
    if (!(event->modifiers() & Qt::ControlModifier) ||
        event->angleDelta().y() == 0) {
        event->ignore();
        return;
    }
    double step = (event->angleDelta().y() > 0) ? 1.25 : 0.8;
    emit zoomRequested(step, event->position().toPoint());
    event->accept();
}

QSize ImageView::sizeHint() const
{
    if (m_image.isNull())
        return QSize(320, 240);
    return QSize(int(m_image.width() * m_zoom), int(m_image.height() * m_zoom));
}
