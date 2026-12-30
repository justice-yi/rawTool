/* RawFormatDialog.cpp - RAW 打开参数对话框实现 */
#include "RawFormatDialog.h"
#include "core/raw_loader.h"
#include <QComboBox>
#include <QRadioButton>
#include <QCheckBox>
#include <QSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGroupBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QLabel>

RawFormatDialog::RawFormatDialog(ItRawFormat &fmt, qint64 fileSize, QWidget *parent)
    : QDialog(parent), m_fmt(fmt), m_fileSize(fileSize)
{
    setWindowTitle(tr("Raw Format"));
    setMinimumWidth(300);

    QVBoxLayout *v = new QVBoxLayout(this);
    QFormLayout *f = new QFormLayout;

    m_fileSizeLabel = new QLabel;
    m_bits = new QComboBox;
    m_bits->addItem("10 bit", int(IT_BITS_10));
    m_bits->addItem("12 bit", int(IT_BITS_12));
    m_bits->addItem("14 bit", int(IT_BITS_14));
    m_bits->addItem("16 bit", int(IT_BITS_16));
    m_bits->addItem("8 bit",  int(IT_BITS_8));

    m_pattern = new QComboBox;
    m_pattern->addItem("RGGB", int(IT_PAT_RGGB));
    m_pattern->addItem("GRBG", int(IT_PAT_GRBG));
    m_pattern->addItem("GBRG", int(IT_PAT_GBRG));
    m_pattern->addItem("BGGR", int(IT_PAT_BGGR));

    m_width  = new QSpinBox; m_width->setRange(1, 16384);
    m_height = new QSpinBox; m_height->setRange(1, 16384);
    m_dummyRows = new QSpinBox; m_dummyRows->setRange(0, 256);
    m_dummyCols = new QSpinBox; m_dummyCols->setRange(0, 256);

    /* 已知传感器尺寸（对应原程序 .data 内置表）*/
    m_knownSizes = new QComboBox;
    int kw[32], kh[32];
    int nKnown = it_raw_known_sizes(kw, kh, 32);
    m_knownSizes->addItem(tr("custom"), -1);
    for (int i = 0; i < nKnown; i++)
        m_knownSizes->addItem(QString("%1 x %2").arg(kw[i]).arg(kh[i]), i);
    connect(m_knownSizes, &QComboBox::currentIndexChanged, this,
            [this](int idx) {
                int i = m_knownSizes->itemData(idx).toInt();
                if (i < 0) return;
                int kw2[32], kh2[32];
                it_raw_known_sizes(kw2, kh2, 32);
                /* 显式选用已知尺寸：宽高成对生效，不让自动高度覆盖用户选择 */
                m_width->blockSignals(true);
                m_width->setValue(kw2[i]);
                m_width->blockSignals(false);
                m_height->setValue(kh2[i]);
            });

    /* 位深 / 宽度变化 → 按文件长度重算高度；宽高变化 → known size 下拉联动 */
    connect(m_bits, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &RawFormatDialog::updateAutoHeight);
    connect(m_width, qOverload<int>(&QSpinBox::valueChanged),
            this, &RawFormatDialog::updateAutoHeight);
    connect(m_width, qOverload<int>(&QSpinBox::valueChanged),
            this, &RawFormatDialog::syncKnownSize);
    connect(m_height, qOverload<int>(&QSpinBox::valueChanged),
            this, &RawFormatDialog::syncKnownSize);
    m_width->setToolTip(tr("V size is derived from the file: "
                           "file size / (H size x bytes per pixel)"));

    f->addRow(tr("file size"), m_fileSizeLabel);
    f->addRow(tr("known size"), m_knownSizes);
    f->addRow(tr("bit resolution"), m_bits);
    f->addRow(tr("Bayer Pattern"),  m_pattern);
    f->addRow(tr("H size"),         m_width);
    f->addRow(tr("V size"),         m_height);
    f->addRow(tr("dummy rows (skip)"), m_dummyRows);
    f->addRow(tr("dummy cols (skip)"), m_dummyCols);

    QGroupBox *gb = new QGroupBox(tr("Byte order (10/12/14/16 bit)"));
    QHBoxLayout *hb = new QHBoxLayout(gb);
    m_lh = new QRadioButton("LH");
    m_hl = new QRadioButton("HL");
    hb->addWidget(m_lh);
    hb->addWidget(m_hl);
    /* 原程序 Order 组里的 byr 复选框：两字节按 低字节×4 + 高字节 组合 */
    m_byr = new QCheckBox("byr");
    m_byr->setToolTip(tr("Same as the 'byr' box of the original Raw Format "
                         "dialog: the two bytes of a pixel are combined as "
                         "low byte x 4 + high byte instead of "
                         "high byte x 256 + low byte."));
    hb->addWidget(m_byr);
    hb->addStretch(1);

    v->addLayout(f);
    v->addWidget(gb);

    QDialogButtonBox *bb = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(bb);

    int idxBits = m_bits->findData(int(m_fmt.bits));
    m_bits->setCurrentIndex(idxBits < 0 ? 0 : idxBits);
    int idxPat = m_pattern->findData(int(m_fmt.pattern));
    m_pattern->setCurrentIndex(idxPat < 0 ? 0 : idxPat);
    m_width->setValue(m_fmt.width  > 0 ? m_fmt.width  : 640);
    m_height->setValue(m_fmt.height > 0 ? m_fmt.height : 480);
    m_dummyRows->setValue(m_fmt.dummy_rows);
    m_dummyCols->setValue(m_fmt.dummy_cols);
    (m_fmt.order == IT_BYTEORDER_HL ? m_hl : m_lh)->setChecked(true);
    m_byr->setChecked(m_fmt.special != 0);
    updateAutoHeight();         /* 初值就位后再按文件长度定高度 */
    syncKnownSize();
}

/* 按文件长度自动推算高度：V size = 文件字节数 ÷ (H size × 每像素字节)。
 * 除不尽（位深或宽度选错、文件带帧头/行填充）时保留现值并提示。 */
void RawFormatDialog::updateAutoHeight()
{
    if (m_fileSize <= 0) {
        m_fileSizeLabel->setText(tr("n/a"));
        return;
    }
    int bpp = it_bits_bytes_per_pixel(m_bits->currentData().toInt());
    qint64 rowBytes = qint64(m_width->value()) * bpp;
    qint64 rows = rowBytes > 0 ? m_fileSize / rowBytes : 0;
    if (rows > 0 && rows * rowBytes == m_fileSize) {
        m_fileSizeLabel->setText(tr("%1 bytes  =  %2 x %3 x %4")
                                 .arg(m_fileSize).arg(m_width->value())
                                 .arg(rows).arg(bpp));
        m_fileSizeLabel->setStyleSheet(QString());
        m_fileSizeLabel->setToolTip(QString());
        m_height->setValue(int(qMin(rows, qint64(m_height->maximum()))));
    } else {
        m_fileSizeLabel->setText(tr("%1 bytes  (not a multiple of %2 x %3)")
                                 .arg(m_fileSize).arg(m_width->value()).arg(bpp));
        m_fileSizeLabel->setStyleSheet(QStringLiteral("color: #b25000;"));
        m_fileSizeLabel->setToolTip(tr("File size does not match H size x bytes "
                                       "per pixel: check bit resolution / H size, "
                                       "or the file has header/padding"));
    }
}

/* 宽高与已知分辨率表匹配时下拉框联动选中，否则回到 custom */
void RawFormatDialog::syncKnownSize()
{
    int kw[32], kh[32];
    int n = it_raw_known_sizes(kw, kh, 32);
    int idx = 0;                            /* 第 0 项为 custom */
    for (int i = 0; i < n; i++) {
        if (kw[i] == m_width->value() && kh[i] == m_height->value()) {
            idx = i + 1;
            break;
        }
    }
    m_knownSizes->blockSignals(true);
    m_knownSizes->setCurrentIndex(idx);
    m_knownSizes->blockSignals(false);
}

void RawFormatDialog::applyToFormat()
{
    m_fmt.bits    = ItBitDepth(m_bits->currentData().toInt());
    m_fmt.pattern = ItBayerPattern(m_pattern->currentData().toInt());
    m_fmt.width   = m_width->value();
    m_fmt.height  = m_height->value();
    m_fmt.order   = m_hl->isChecked() ? IT_BYTEORDER_HL : IT_BYTEORDER_LH;
    m_fmt.special = m_byr->isChecked() ? 1 : 0;
    /* dummy 裁剪不得吃掉全部有效行列（换文件时旧值可能超界）*/
    m_fmt.dummy_rows = qBound(0, m_dummyRows->value(), m_fmt.height - 1);
    m_fmt.dummy_cols = qBound(0, m_dummyCols->value(), m_fmt.width - 1);
}
