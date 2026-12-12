/*
 * Tallyfox Studio - QR codes (for links a phone should open)
 */
#include "qr-code.hpp"

#include "../thirdparty/qrcodegen.hpp"

#include <QPainter>

namespace QrCode {

static bool encode(const QString &text, qrcodegen::QrCode *out)
{
	try {
		*out = qrcodegen::QrCode::encodeText(text.toUtf8().constData(), qrcodegen::QrCode::Ecc::MEDIUM);
		return true;
	} catch (const std::exception &) {
		return false; /* longer than a QR code holds */
	}
}

QImage image(const QString &text, int scale)
{
	qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText("", qrcodegen::QrCode::Ecc::LOW);
	if (!encode(text, &qr))
		return QImage();
	const int border = 4;
	const int n = qr.getSize();
	const int px = (n + 2 * border) * scale;
	QImage img(px, px, QImage::Format_RGB32);
	img.fill(Qt::white);
	QPainter p(&img);
	p.setPen(Qt::NoPen);
	p.setBrush(Qt::black);
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++)
			if (qr.getModule(x, y))
				p.drawRect((x + border) * scale, (y + border) * scale, scale, scale);
	return img;
}

QByteArray svg(const QString &text)
{
	qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText("", qrcodegen::QrCode::Ecc::LOW);
	if (!encode(text, &qr))
		return QByteArray();
	const int border = 4;
	const int n = qr.getSize();
	QByteArray path;
	for (int y = 0; y < n; y++)
		for (int x = 0; x < n; x++)
			if (qr.getModule(x, y))
				path += "M" + QByteArray::number(x + border) + "," + QByteArray::number(y + border) +
					"h1v1h-1z";
	const QByteArray dim = QByteArray::number(n + 2 * border);
	return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + dim + " " + dim +
	       "\" shape-rendering=\"crispEdges\"><rect width=\"100%\" height=\"100%\" fill=\"#fff\"/><path d=\"" +
	       path + "\" fill=\"#000\"/></svg>";
}

} // namespace QrCode
