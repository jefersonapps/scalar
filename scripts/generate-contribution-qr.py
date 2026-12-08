"""Generate the offline Pix asset and QML data. Build-time dependency: segno."""

import argparse
import binascii
import json
from pathlib import Path
import unicodedata

import segno


def field(tag, value):
    return f"{tag}{len(value.encode('utf-8')):02d}{value}"


def normalized(value, limit):
    return unicodedata.normalize("NFKD", value).encode("ascii", "ignore").decode().upper()[:limit]


def payload(key, receiver, city):
    account = field("00", "br.gov.bcb.pix") + field("01", key)
    body = (field("00", "01") + field("26", account) + field("52", "0000")
            + field("53", "986") + field("58", "BR")
            + field("59", normalized(receiver, 25)) + field("60", normalized(city, 15))
            + field("62", field("05", "***")) + "6304")
    return body + f"{binascii.crc_hqx(body.encode('utf-8'), 0xFFFF):04X}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--key", default="6616c0e2-79f6-44c5-b067-0b8003f44aa6")
    parser.add_argument("--receiver", default="Jeferson Leite da Costa Nunes")
    parser.add_argument("--city", default="Sumé")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent
    destination = root / "assets" / "donations" / "pix.png"
    destination.parent.mkdir(parents=True, exist_ok=True)
    code = payload(args.key, args.receiver, args.city)
    segno.make_qr(code, error="m", encoding="utf-8", boost_error=False).save(destination, scale=8, border=4)
    properties = {"pixKey": args.key, "receiverName": args.receiver, "city": args.city, "pixPayload": code}
    data = "import QtQuick\nQtObject {\n" + "".join(
        f"    readonly property string {key}: {json.dumps(value, ensure_ascii=False)}\n"
        for key, value in properties.items()) + "}\n"
    (root / "qml" / "dialogs" / "ContributionData.qml").write_text(data, encoding="utf-8")
    print(f"Generated {destination.name}; payload length: {len(code)}; CRC: {code[-4:]}")
