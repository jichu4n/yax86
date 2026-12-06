#include "shared/ui/box.h"

#include <stddef.h>
#include <string.h>

enum {
  // Code page 437's double-lined box, and the single line that separates
  // sections inside it.
  kBoxTopLeft = 0xC9,
  kBoxTopRight = 0xBB,
  kBoxBottomLeft = 0xC8,
  kBoxBottomRight = 0xBC,
  kBoxHorizontal = 0xCD,
  kBoxVertical = 0xBA,
  kBoxSeparatorLeft = 0xC7,
  kBoxSeparatorRight = 0xB6,
  kBoxSeparator = 0xC4,
};

void BoxBlankRow(BoxTextRow* row, uint8_t columns) {
  if (columns < 2) {
    return;
  }
  row->chars[0] = kBoxVertical;
  row->attrs[0] = kBoxAttrBorder;
  for (uint8_t i = 1; i + 1 < columns; ++i) {
    row->chars[i] = ' ';
    row->attrs[i] = kBoxAttrText;
  }
  row->chars[columns - 1] = kBoxVertical;
  row->attrs[columns - 1] = kBoxAttrBorder;
}

void BoxEdgeRow(
    BoxTextRow* row, uint8_t columns, bool is_top, const char* title) {
  if (columns < 2) {
    return;
  }
  row->chars[0] = is_top ? kBoxTopLeft : kBoxBottomLeft;
  for (uint8_t i = 1; i + 1 < columns; ++i) {
    row->chars[i] = kBoxHorizontal;
  }
  row->chars[columns - 1] = is_top ? kBoxTopRight : kBoxBottomRight;
  for (uint8_t i = 0; i < columns; ++i) {
    row->attrs[i] = kBoxAttrBorder;
  }
  if (title == NULL || columns < 4) {
    return;
  }
  size_t length = strlen(title);
  if (length > (size_t)(columns - 4)) {
    length = (size_t)(columns - 4);
  }
  // The title, with a space either side, over the middle of the edge.
  uint8_t column = (uint8_t)((columns - length - 2) / 2);
  row->chars[column] = ' ';
  row->attrs[column++] = kBoxAttrTitle;
  for (size_t i = 0; i < length; ++i) {
    row->chars[column] = (uint8_t)title[i];
    row->attrs[column++] = kBoxAttrTitle;
  }
  row->chars[column] = ' ';
  row->attrs[column] = kBoxAttrTitle;
}

void BoxSeparatorRow(BoxTextRow* row, uint8_t columns) {
  if (columns < 2) {
    return;
  }
  row->chars[0] = kBoxSeparatorLeft;
  for (uint8_t i = 1; i + 1 < columns; ++i) {
    row->chars[i] = kBoxSeparator;
  }
  row->chars[columns - 1] = kBoxSeparatorRight;
  for (uint8_t i = 0; i < columns; ++i) {
    row->attrs[i] = kBoxAttrBorder;
  }
}

void BoxPutText(
    BoxTextRow* row, uint8_t columns, uint8_t column, const char* text,
    uint8_t attr) {
  while (*text != '\0' && column + 1 < columns) {
    row->chars[column] = (uint8_t)*text++;
    row->attrs[column++] = attr;
  }
}

void BoxItemTextRow(
    BoxTextRow* row, uint8_t columns, const char* text, bool is_selected) {
  BoxBlankRow(row, columns);
  if (is_selected) {
    for (uint8_t i = 1; i + 1 < columns; ++i) {
      row->attrs[i] = kBoxAttrSelected;
    }
  }
  BoxPutText(
      row, columns, 3, text, is_selected ? kBoxAttrSelected : kBoxAttrText);
}

void BoxItemRow(
    BoxTextRow* row, uint8_t columns, const BoxItem* item, bool is_selected) {
  BoxItemTextRow(row, columns, item->text, is_selected);
  if (item->opens_box && columns >= 4) {
    row->chars[columns - 3] = '>';
  }
}

void BoxPlace(Box* box, uint8_t columns, uint8_t rows) {
  if (columns > kBoxMaxColumns) {
    columns = kBoxMaxColumns;
  }
  if (rows > kBoxMaxRows) {
    rows = kBoxMaxRows;
  }
  box->columns = columns;
  box->rows = rows;
  box->column = (uint8_t)((kBoxMaxColumns - columns) / 2);
  box->row = (uint8_t)((kBoxGuestRows - rows) / 2);
}
