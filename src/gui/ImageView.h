/* ImageView.h - 缩放图像视图 + 像素取色（复刻 0x421850 的
 * "Bayer_%s of %s" / "RGBA: (%d, %d, %d, %d)" 交互）*/
#ifndef IMAGEVIEW_H
#define IMAGEVIEW_H

#include <QWidget>
#include <QImage>
#include <QString>
#include <QRect>

class ImageView : public QWidget {
    Q_OBJECT
public:
    explicit ImageView(QWidget *parent = nullptr);

    void setRgbImage(const QImage &img);
    void setBayerPixelText(bool valid, int x, int y, const QString &patternName);
    void setZoom(double factor);
    /* 图像在静止的光标下移动之后（滚动、右键拖动、框选跳转、缩放）重新取光标
     * 下的像素：坐标与读数立即跟着变，不用等用户再动鼠标 */
    void refreshHover();
    /* 像素精确显示：放大（zoom>=1）用最近邻、不插值，屏幕 1 像素就是图像 1 像素
     * （RAW 原始预览用，避免放大插值把噪声抹平）；关闭时放大才平滑变换。
     * 缩小（zoom<1）无论开关都是面积平均：每个图像像素都参与，不抽点。 */
    void setPixelExact(bool on) { m_pixelExact = on; update(); }
    bool hasImage() const { return !m_image.isNull(); }
    void setLoupeEnabled(bool on) { m_loupeEnabled = on; update(); }
    bool loupeEnabled() const { return m_loupeEnabled; }
    void clearSelection();
    QRect selection() const { return m_selRect; }
    double zoom() const { return m_zoom; }

signals:
    void pixelHovered(int x, int y, int r, int g, int b);
    void pixelClicked(int x, int y);
    void regionSelected(const QRect &roi);   /* 图像坐标 ROI */
    /* Ctrl+滚轮缩放请求：MainWindow 以 widgetPos（控件坐标）为锚调整滚动 */
    void zoomRequested(double factor, const QPoint &widgetPos);
    /* 缩放比例已变（setZoom 之后）：MainWindow 据此刷新状态栏 */
    void zoomChanged(double factor);
    /* 右键拖动平移：MainWindow 按 dx/dy（滚动条应移动的增量）调整滚动 */
    void panRequested(int dx, int dy);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    QSize sizeHint() const override;

private:
    QPointF toImageCoord(const QPoint &widgetPos) const;
    void hoverAt(const QPoint &pos);      /* 取色 + 框选跟随（控件坐标）*/
    QRect visibleRect() const;            /* 视口里露出来的那部分（控件坐标）*/

    QImage  m_image;
    QImage  m_scaled;         /* 缩小显示用的面积平均结果（按当前缩放比缓存）*/
    double  m_zoom = 1.0;
    bool    m_pixelExact = false;   /* 见 setPixelExact */
    bool    m_hasBayerText = false;
    QString m_bayerText;
    bool    m_selecting = false;
    QPoint  m_selStartImg;      /* 图像坐标 */
    QRect   m_selRect;          /* 当前框选（图像坐标，空=无）*/
    bool    m_panning = false;  /* 右键按住拖动中 */
    QPoint  m_panLast;          /* 拖动的上次位置（控件坐标）*/
    bool    m_loupeEnabled = true;
    QPoint  m_cursorPos;        /* 控件坐标（leaveEvent 后无效）*/
    QPoint  m_cursorGlobal;     /* 同一位置的全局坐标：图像滚动/缩放后据此重算 */
    bool    m_cursorInside = false;
    int     m_lastHoverX = -1;  /* 上次取色图像坐标（节流判定）*/
    int     m_lastHoverY = -1;
};

#endif /* IMAGEVIEW_H */
