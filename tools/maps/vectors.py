"""Prepare offline Maps concept vectors from a private POI1 file."""
import argparse
import math
from pathlib import Path
import re
import struct
import unicodedata


# Each row defines a dimension, query aliases, OSM cues, then related
# concepts with decreasing weights. Multiword OSM cues use underscores.
# Query-only intents such as "snack" can match several kinds of places.
CONCEPTS = """
coffee cafe café espresso こーひー こおひい こーひーや こーひーてん かふぇ きっさてん 珈琲 喫茶店|coffee cafe café espresso 珈琲 喫茶 カフェ コーヒー|break drink snack tea
tea matcha おちゃ こうちゃ まっちゃ 茶|tea matcha 茶房 紅茶 抹茶|drink break coffee
drink drinks thirsty のみもの のどかわいた のどがかわいた 飲み物|beverages drinks|tea coffee vending convenience
snack snacks nibble こばら こばらがすいた けいしょく 軽食|snacks snack|bakery sweets coffee fastfood
break rest relax resting pause ひとやすみ やすみたい きゅうけい すわりたい 休憩|bench picnic_site|park coffee tea plaza
food meal eat hungry lunch dinner breakfast おなかすいた おなかがすいた ごはん たべたい らんち ゆうしょく 食事|restaurant food_court canteen レストラン 食堂|fastfood deli noodles sushi
fastfood burger burgers はんばーがー ふぁすとふーど|fast_food burger hamburger ハンバーガー|food snack
bakery bread パン ぱん ぱんや べーかりー|bakery bread パン屋 ベーカリー|snack coffee sweets food
sweets cake dessert candy chocolate おかし あまいもの けーき 和菓子 おやつ|confectionery pastry ice_cream chocolate cake sweets candy 菓子 ケーキ|snack souvenir tea
souvenir souvenirs gift gifts present おみやげ おくりもの 土産|souvenir souvenirs gift gifts 土産|sweets shopping mall
deli bento べんとう おべんとう 弁当|deli bento 弁当|food snack convenience
noodles ramen udon soba らーめん そば うどん 麺|ramen udon soba noodle noodles ラーメン うどん そば 蕎麦 麺|food fastfood
sushi seafood すし おすし 寿司|sushi seafood 寿司 鮨|food
bar pub beer alcohol drinksout おさけ びーる いざかや 居酒屋|pub bar biergarten brewery izakaya 居酒屋|nightlife drink food
convenience konbini こんびに|convenience kiosk コンビニ|snack drink shopping grocery
grocery groceries supermarket すーぱー しょくりょうひん|supermarket greengrocer grocery|shopping convenience food
vending じはんき じどうはんばいき|vending_machine 自販機|drink
shopping shop shops store buy かいもの みせ 買い物|shop retail|mall grocery clothes
mall department でぱーと ひゃっかてん 百貨店|mall department_store 百貨店|shopping souvenir clothes
clothes fashion shoes ふく くつ|clothes fashion shoes tailor|shopping
books bookstore ほんや しょてん 書店|books bookstore 書店|shopping library
electronics mobile phone でんきや けいたい|electronics mobile_phone computer|shopping
toys hobby おもちゃ|toys hobby anime|shopping souvenir
beauty haircut salon びよういん|hairdresser beauty barber|shopping
park garden greenery nature こうえん にわ みどり 公園|park garden common recreation_ground 公園 庭園|break plaza walk
plaza square ひろば 広場|square plaza 広場|break park walk
walk stroll さんぽ 散歩|promenade hiking trail|park plaza view
shelter rain あまやどり 雨宿り|shelter|break
toilet toilets restroom wc といれ おてあらい 便所|toilets restroom トイレ|
view viewpoint scenic panorama けしき てんぼう 展望|viewpoint photopoint 展望|tourism walk
tourism sightseeing visit attraction かんこう 観光|attraction tourist 観光|museum history view art
information guide help あんないじょ 案内所|information visitor_centre 案内所|tourism
museum びじゅつかん はくぶつかん 美術館 博物館|museum 美術館 博物館|art tourism history
art gallery あーと|gallery artwork ギャラリー|museum tourism
history historic monument れきし きねんひ 記念碑|historic memorial monument archaeological_site 記念碑|tourism
temple shrine じんじゃ おてら 神社 寺院|place_of_worship shrine temple 神社 寺院|history tourism
library としょかん 図書館|library 図書館|books
school university がっこう だいがく 学校 大学|school university college kindergarten 学校 大学|library
nightlife karaoke club からおけ|karaoke nightclub カラオケ|bar
sports gym じむ うんどう|sports fitness_centre sports_centre stadium|walk
hotel lodging stay sleep ほてる やど とまりたい 宿泊|hotel hostel guest_house motel ホテル 旅館|tourism
train station rail えき でんしゃ てつどう 駅|station train rail railway 鉄道|subway platform transit
subway metro ちかてつ めとろ 地下鉄|subway metro 地下鉄|train transit
platform boarding のりば ほーむ 乗り場|platform 乗り場|train transit
bus ばす ばすてい バス停|bus bus_stop bus_station バス停|transit
taxi cab たくしー|taxi タクシー|transit
transit transport transfer のりかえ こうつう 乗換|public_transport stop_position|train bus subway taxi
ticket tickets きっぷ けんばいき|ticket tickets ticket_machine きっぷ|transit train
bicycle bike cycling じてんしゃ ちゅうりんじょう 自転車|bicycle bike cycling 自転車|transit
parking car ちゅうしゃじょう 駐車場|parking car motorcycle 駐車場|transit
charging charger battery じゅうでん 充電|charging_station battery 充電|electronics
bank banking ぎんこう 銀行|bank 銀行|atm money
atm cash えーてぃーえむ げんきん|atm|bank money
money exchange currency りょうがえ 両替|bureau_de_change currency 両替|bank atm
post mail postal ゆうびんきょく ぽすと 郵便局|post_office post_box postal 郵便局|civic
police koban こうばん けいさつ 交番 警察|police guardhouse 交番 警察|civic
medical hospital clinic doctor doctors びょういん くりにっく 病院|hospital clinic doctors 医院 病院 クリニック|pharmacy
pharmacy medicine drugstore くすり やっきょく 薬局|pharmacy chemist drugstore 薬局 ドラッグストア|medical
dentist dental はいしゃ しか 歯科|dentist dental 歯科|medical
civic government public しやくしょ やくしょ 市役所|government townhall courthouse community_centre 市役所 区役所|office
office business company おふぃす かいしゃ|office company offices commercial|work
work coworking workspace しごと こわーきんぐ|coworking coworking_space コワーキング|office
event events conference いべんと かいぎ|events conference conference_centre events_venue|tourism
building architecture tower びる たてもの 建物|building skyscraper tower|office
""".strip().splitlines()

HEADER = struct.Struct("<4sIII")
POI = struct.Struct("<hh60s64s")
VECTOR = struct.Struct("<64f")
WORD_BYTES = 48


def fold(text):
    text = unicodedata.normalize("NFKC", text).lower()
    return "".join(chr(ord(c) - 0x60) if "ァ" <= c <= "ヶ" else c for c in text)


def normalize(values):
    length = math.sqrt(sum(v*v for v in values))
    return [v / length for v in values] if length else values


def vocabulary():
    definitions = [line.split("|") for line in CONCEPTS]
    ids = {aliases.split()[0]: i for i, (aliases, _, _) in enumerate(definitions)}
    if len(ids) != 64 or len(definitions) != 64:
        raise ValueError("Expected exactly 64 unique concepts")
    profiles, words, cues = [], {}, []
    for i, (aliases, triggers, related) in enumerate(definitions):
        weights = [0.0]*64
        weights[i] = 1.0
        for rank, name in enumerate(related.split()):
            weights[ids[name]] = .46 / (1 + .3*rank)
        profile = normalize(weights)
        profiles.append(profile)
        for word in aliases.split():
            key = fold(word).encode("utf-8")
            if len(key) >= WORD_BYTES or words.setdefault(key, profile) != profile:
                raise ValueError(f"Bad query alias: {word}")
        cues.append([fold(word).replace("_", " ") for word in triggers.split()])
    return profiles, words, cues


PROFILES, WORDS, CUES = vocabulary()


def features(name, tags):
    # English cues match complete words, Japanese cues can occur inside a name.
    def tokens(text):
        return " " + " ".join(re.findall("[a-z0-9é]+", text)) + " "

    name, tags = fold(name), fold(tags)
    name_words, tag_words = tokens(name), tokens(tags)
    scores = [0.0]*64
    for i, cues in enumerate(CUES):
        weight = 0
        for cue in cues:
            if cue.isascii() or cue == "café":
                marker = " " + cue + " "
                if marker in tag_words:
                    weight = max(weight, 1 if tag_words.startswith(marker) else .7)
                elif marker in name_words:
                    weight = max(weight, .6)
            elif cue in name or cue in tags:
                weight = max(weight, .85)
        if weight:
            for j, value in enumerate(PROFILES[i]):
                scores[j] += weight * value
    return normalize(scores)


def fnv1a(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value


def convert(data, *, bounds=(-700,-530,700,530)):
    west, south, east, north = bounds
    count, extra = divmod(len(data)-4, POI.size)
    if data[:4] != b"POI1" or not 1 <= count <= 2048 or extra or len(WORDS) > 1024:
        raise ValueError("Invalid places file or dictionary size")
    output = bytearray(HEADER.pack(b"VEC1", count, len(WORDS), fnv1a(data)))
    for x, y, name, tags in POI.iter_unpack(data[4:]):
        if not name[0] or name[-1] or tags[-1] or not (west <= x <= east and south <= y <= north):
            raise ValueError("Invalid place record")
        fields = (field.partition(b"\0")[0].decode("utf-8") for field in (name, tags))
        output.extend(VECTOR.pack(*features(*fields)))
    for word, values in sorted(WORDS.items()):
        output.extend(word.ljust(WORD_BYTES, b"\0"))
        output.extend(VECTOR.pack(*values))
    return output


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result = convert(args.source.read_bytes())
    args.output.write_bytes(result)
    _, rows, words, checksum = HEADER.unpack_from(result)
    print(f"Maps vectors: {rows} rows, {words} aliases, {len(result)} bytes, POI1 {checksum:08x}")
