"""Prints the EDEN copy protection code table from CODELIST.ENC.

CODELIST.ENC (a member of ARMOUR's SHADOW archive, LZSS) is 3456 ASCII digits:
8 pages x 3 blocks x 6 rows x 4 columns of 6-digit codes, no separators.
ARMOUR (1BAA:811B, run-time segments) picks the code at

    offset = (page - 3) * 0x1B0 + (block - 1) * 0x90 + (row - 1) * 0x18 + (column - 1) * 6

where page is 3..10 (as printed in the manual), block 1..3, row 1..6, column 1..4.
See docs/formats/CODELIST.md.

usage: codelist.py [CODELIST.ENC] [page block row column]
  With no file, build/data/armour/CODELIST.ENC is used (written by extract_all.py);
  with page/block/row/column, prints that single code.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT = os.path.join(os.path.dirname(HERE), 'build', 'data', 'armour', 'CODELIST.ENC')

PAGES, BLOCKS, ROWS, COLS, DIGITS = 8, 3, 6, 4, 6
FIRST_PAGE = 3


def offset(page, block, row, col):
    return (page - FIRST_PAGE) * 0x1B0 + (block - 1) * 0x90 + (row - 1) * 0x18 + (col - 1) * DIGITS


def code(data, page, block, row, col):
    o = offset(page, block, row, col)
    return data[o:o + DIGITS].decode('ascii')


def main():
    args = sys.argv[1:]
    path = DEFAULT
    if args and not args[0].isdigit():
        path = args.pop(0)
    data = open(path, 'rb').read()
    if len(data) != PAGES * BLOCKS * ROWS * COLS * DIGITS:
        print('warning: %d bytes, expected %d' % (len(data), PAGES * BLOCKS * ROWS * COLS * DIGITS))
    if len(args) == 4:
        p, b, r, c = (int(a) for a in args)
        print(code(data, p, b, r, c))
        return
    for page in range(FIRST_PAGE, FIRST_PAGE + PAGES):
        print('Page %d' % page)
        for block in range(1, BLOCKS + 1):
            print('  Block %d   %s' % (block, '  '.join('col %d ' % c for c in range(1, COLS + 1))))
            for row in range(1, ROWS + 1):
                print('    row %d   %s' % (row, '  '.join(code(data, page, block, row, c)
                                                         for c in range(1, COLS + 1))))
        print()


if __name__ == '__main__':
    main()
