/* RawFormatDialog.h - RAW 打开参数（复刻 DIALOG 182 "Raw Format"：
 * 位深 8~16 按钮组、H size / V size、HL/LH 字节序 + byr 特殊排列、Bayer 排列）*/
#ifndef RAWFORMATDIALOG_H
#define RAWFORMATDIALOG_H

#include <QDialog>
#include "core/itypes.h"

class QSpinBox;
class QComboBox;
class QRadioButton;
class QCheckBox;
class QDialogButtonBox;
class QLabel;

class RawFormatDialog : public QDialog {
    Q_OBJECT
public:
    /* fileSize：RAW 文件字节数。>0 时按「文件长度 ÷ (宽 × 每像素字节)」自动
     * 推算高度（位深或宽度一变即重算）；ASCII .dat 等文本格式传 0 关闭。*/
    explicit RawFormatDialog(ItRawFormat &fmt, qint64 fileSize = 0,
                             QWidget *parent = nullptr);
    void applyToFormat();

private slots:
    void updateAutoHeight();      /* 位深 / 宽度变化 → 重算 V size */

private:
    void syncKnownSize();         /* 宽高匹配已知分辨率时联动下拉框 */

    ItRawFormat &m_fmt;
    qint64      m_fileSize;
    QLabel      *m_fileSizeLabel;
    QComboBox   *m_bits;
    QComboBox   *m_pattern;
    QComboBox   *m_knownSizes;
    QRadioButton *m_lh, *m_hl;
    QCheckBox    *m_byr;
    QSpinBox    *m_width, *m_height;
    QSpinBox    *m_dummyRows, *m_dummyCols;
};

#endif /* RAWFORMATDIALOG_H */
