"""Makes launcher/fonts/*.ttf, the launcher's three text styles, from the variable Archivo font.

Source: https://github.com/google/fonts/tree/main/ofl/archivo (SIL Open Font License 1.1, notice in
third_party_notices/Archivo-OFL.txt). Each file is one fixed width and weight, cut down to Latin letters,
with figures of equal width, so that numbers do not move while they change. The results are committed;
run this only to change a style. Needs fonttools: pip install fonttools

    python launcher/fonts/make_fonts.py <Archivo[wdth,wght].ttf>
"""
import sys
from pathlib import Path
from fontTools.subset import Options, Subsetter
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

OUT = Path(__file__).resolve().parent
STYLES = {'Text': (100, 400), 'Medium': (100, 500), 'Title': (115, 600)}
KEEP = [*range(0x20, 0x7F), *range(0xA0, 0x180), 0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC, 0x2122]

for name, (width, weight) in STYLES.items():
    font = instantiateVariableFont(TTFont(sys.argv[1]), {'wdth': width, 'wght': weight})
    gsub, figures = font['GSUB'].table, {}
    for record in gsub.FeatureList.FeatureRecord:
        if record.FeatureTag == 'tnum':
            for i in record.Feature.LookupListIndex:
                for table in gsub.LookupList.Lookup[i].SubTable:
                    figures.update(getattr(table, 'ExtSubTable', table).mapping)
    for table in font['cmap'].tables:
        for code, glyph in list(table.cmap.items()):
            if chr(code).isdigit(): table.cmap[code] = figures.get(glyph, glyph)
    options = Options()
    options.layout_features = ['kern', 'liga', 'ccmp', 'locl', 'mark', 'mkmk']
    options.hinting, options.name_IDs = False, [0, 1, 2, 3, 4, 5, 6, 13, 14]
    subset = Subsetter(options); subset.populate(unicodes=KEEP); subset.subset(font)
    family = f'PT5 Archivo {name}'
    for record in font['name'].names:
        value = {1: family, 2: 'Regular', 3: family, 4: family, 6: family.replace(' ', '')}.get(record.nameID)
        if value: record.string = value
    font['OS/2'].usWeightClass, font['OS/2'].usWidthClass = 400, 5   # one plain style per family
    font['OS/2'].fsSelection = font['OS/2'].fsSelection & ~0x21 | 0x40
    font['head'].macStyle = 0
    font.save(OUT / f'Archivo-{name}.ttf')
    print(name, (OUT / f'Archivo-{name}.ttf').stat().st_size, 'bytes; figures:', len(figures))
