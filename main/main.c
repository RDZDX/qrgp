#include "qrgp.h"

VMUINT8* buffer;
VMWCHAR file_pathw[100];
VMINT qVersion = 9;

#define QR_MAX_VERSION 12
#define QR_V4_MAX_BYTES 50
#define QR_V9_MAX_BYTES 230
#define QR_V12_MAX_BYTES 367

#define QR_V4_BYTE_MAX 78
#define QR_V9_BYTE_MAX 230
#define QR_V12_BYTE_MAX 367

#define QR_V4_ALNUM_MAX 114
#define QR_V9_ALNUM_MAX 335
#define QR_V12_ALNUM_MAX 535

#define QR_V4_NUM_MAX 187
#define QR_V9_NUM_MAX 552
#define QR_V12_NUM_MAX 883

#define QR_MAX_CHUNK QR_V12_NUM_MAX

typedef enum {
    QR_MODE_NUMERIC,
    QR_MODE_ALPHANUMERIC,
    QR_MODE_BYTE
} QR_TEXT_MODE;

static QR_TEXT_MODE qr_text_mode = QR_MODE_BYTE;
static VMINT qr_v4_limit = 50;
static VMINT qr_v9_limit = 230;
static VMINT qr_v12_limit = 367;
static VMINT32 input_editor = 0;
static VMINT sw = 0;
static VMINT sh = 0;
static VMINT input_h = 0;
static VMBOOL history_visible = VM_FALSE;

#define SMS_CONTENT_BUFFER_BYTES 2048
#define INITIAL_UCS2_BYTES 4096
#define MAX_UCS2_BYTES (512 * 1024)
#define READ_CHUNK_BYTES 2048
#define VM_CHSET_DEST_BYTES 4096
#define UCS2_CHUNK_WORDS (VM_CHSET_DEST_BYTES / 2)

static VMUWSTR editor_buffer = NULL;
static VMINT editor_buffer_bytes = 0;
static VMINT editor_text_words = 0;
static VMWCHAR left_label[32];
static VMWCHAR left_label1[32];
static VMWCHAR right_label[32];
static VMWCHAR center_label[32];
static VMWCHAR center_label1[32];
static vm_editor_font_attribute my_font = {0, 0, 0, 18};
static vm_input_mode_enum input_modes[] = {
    VM_INPUT_MODE_MULTITAP_FIRST_UPPERCASE_ABC, VM_INPUT_MODE_123,
    VM_INPUT_MODE_123_SYMBOLS, VM_INPUT_MODE_NONE};
static VMINT* qr_page_offset = NULL;
static VMINT qr_page = 0;
static VMINT qr_pages = 0;
static VMBOOL qr_pagination_valid = VM_FALSE;
static VMCHAR qr_page_text[QR_MAX_CHUNK + 1];
static VMBOOL resizing_editor = VM_FALSE;
static QRCode* cached_qrcode = NULL;
static uint8_t* cached_qrcode_data = NULL;
static VMBOOL qr_cache_valid = VM_FALSE;
static VMINT qr_page_capacity = 0;
static VMBOOL loading_file = VM_FALSE;
static VMBOOL file_text_loaded = VM_FALSE;
static VMWCHAR outfile[100] = {0};
static VMBOOL sms_mode = VM_FALSE;
static VMBOOL app_quitting = VM_FALSE;
static VMBOOL sms_read_pending = VM_FALSE;
static VMINT sms_count = 0;
static VMINT sms_index = 0;
static vm_sms_msg_data_t *sms_message_data = NULL;

static VMINT file_selector_callback(VMWCHAR* filepath, VMINT wlen);
static VMINT load_text_file(VMWSTR filepath);
void handle_sysevt(VMINT message, VMINT param);
VMUINT32 ime_cb(VMINT32 h, vm_editor_message_struct_p m);
void my_vm_update_text_funcptr_cb(VMUINT8* text, VMUINT8* cursor, VMINT32 text_length);
void func_left_key(void);
void func_center_key(void);
void change_label_name(void);
void full_size(void);
void smoll_size(void);
static void qr_update_center_label(void);
void mre_draw_white_rectangle(void);
void qr_generate_current_page(void);
void qr_draw_cached_page(void);
static void qr_free_cache(void);
static VMINT qr_prepare_page(void);
static VMINT qr_update_pages(void);
static VMINT qr_encode_ucs2_char(VMWCHAR ch, VMCHAR* out);
static VMINT qr_ensure_page_capacity(VMINT needed);
static VMINT append_editor_ucs2(VMWSTR text, VMINT words);
static VMINT ensure_editor_capacity(VMINT needed_bytes);
static VMINT qr_get_utf8_length(void);
static VMINT qr_select_version(void);
static VMINT save_history_to_utf8_chunked(VMWSTR outfile_path);
void save_history(void);
void create_auto_filename1(VMWSTR text);
static QR_TEXT_MODE qr_detect_text_mode(void);
static VMINT utf8_sequence_length(VMUINT8 first);
static VMINT utf8_decode_char(const VMUINT8* src, VMINT available, VMUINT32* codepoint);
static VMINT append_to_temp_ucs2(VMWCHAR** buf, VMINT* capacity, VMINT* length, VMWCHAR ch);
static void sms_start_mode(void);
static void sms_read_current(void);
static void sms_next_message(void);
static void sms_leave_mode(void);
static void sms_read_callback(vm_sms_callback_t *callback_data);
static void sms_update_center_label(void);
static void sms_free_message(void);

void vm_main(void) {
    layer_hdl[0] = -1;
    sw = vm_graphic_get_screen_width();
    sh = vm_graphic_get_screen_height();
    input_h = sh - sw - vm_editor_get_softkey_height();

    if (input_h < 1) input_h = 1;

    if (ensure_editor_capacity(INITIAL_UCS2_BYTES) < 0) {
        vm_exit_app();
        return;
    }

    editor_buffer[0] = 0;
    editor_text_words = 0;
    qr_page = 0;
    qr_pages = 0;
    qr_pagination_valid = VM_FALSE;
    qr_page_text[0] = '\0';

    vm_ascii_to_ucs2(left_label, sizeof(left_label), "History");
    vm_ascii_to_ucs2(left_label1, sizeof(left_label1), "Back");
    vm_ascii_to_ucs2(right_label, sizeof(right_label), "Open");
    vm_ascii_to_ucs2(center_label, sizeof(center_label), "SMS");
    vm_ascii_to_ucs2(center_label1, sizeof(center_label1), "Save");
    vm_reg_sysevt_callback(handle_sysevt);
}

void handle_sysevt(VMINT message, VMINT param) {
    switch (message) {
        case VM_MSG_CREATE:
        case VM_MSG_ACTIVE:

            if (layer_hdl[0] == -1) {
                layer_hdl[0] = vm_graphic_create_layer(0, 0, sw, sh, -1);

                if (layer_hdl[0] == -1) return;

                vm_graphic_set_clip(0, 0, sw, sh);
            }

            mre_draw_white_rectangle();

            if (input_editor == 0) {
                input_editor = vm_editor_create(
                    VM_EDITOR_MULTILINE, 0, sw, sw, input_h, editor_buffer,
                    editor_buffer_bytes, VM_FALSE, layer_hdl[0]);

                if (input_editor == 0) {
                    vm_exit_app();
                    return;
                }

                if (input_editor != 0) {
                    vm_editor_set_bg_border_style(
                        input_editor, VM_EDITOR_SINGLE_BORDER, 0x0000, 0x0000);
                    vm_editor_set_multiline_text_font(input_editor, my_font);
                    vm_editor_set_IME(
                        input_editor, VM_INPUT_TYPE_SENTENCE, input_modes,
                        VM_INPUT_MODE_MULTITAP_FIRST_UPPERCASE_ABC, ime_cb);
                    vm_editor_set_update_text_callback(
                        input_editor, my_vm_update_text_funcptr_cb);
                    vm_editor_set_softkey(input_editor, left_label,
                                          VM_LEFT_SOFTKEY, func_left_key);
                    vm_editor_set_softkey(input_editor, center_label,
                                          VM_CENTER_SOFTKEY, func_center_key);
                    vm_editor_set_softkey(input_editor, right_label,
                                          VM_RIGHT_SOFTKEY, change_label_name);

                    if (history_visible) {
                        vm_editor_set_pos(input_editor, 0, 0);
                        vm_editor_set_size(input_editor, sw, sh - vm_editor_get_softkey_height());
                        vm_editor_set_softkey(input_editor, left_label1, VM_LEFT_SOFTKEY, func_left_key);
                        vm_editor_set_softkey(input_editor, center_label1, VM_CENTER_SOFTKEY, func_center_key);
                    }

                    vm_editor_activate(input_editor, VM_FALSE);


if (sms_mode)
{
    sms_update_center_label();
}

                    file_text_loaded = VM_FALSE;
                }
            }

            if (!history_visible) {
                qr_draw_cached_page();
            }

            vm_switch_power_saving_mode(turn_off_mode);
            break;

        case VM_MSG_PAINT:

            vm_switch_power_saving_mode(turn_off_mode);

            if (!history_visible) qr_draw_cached_page();

            if (input_editor != 0) {
                vm_editor_show(input_editor);
                vm_editor_redraw_ime_screen();
            }

            break;

        case VM_MSG_INACTIVE:

            if (input_editor != 0) {
                if (!file_text_loaded) {
                    vm_editor_get_text(input_editor, editor_buffer,
                                       editor_buffer_bytes);
                }

                vm_editor_deactivate(input_editor);
                vm_editor_close(input_editor);
                input_editor = 0;
            }

            if (layer_hdl[0] != -1) {
                vm_graphic_delete_layer(layer_hdl[0]);
                layer_hdl[0] = -1;
            }

            vm_graphic_reset_clip();
            vm_switch_power_saving_mode(turn_on_mode);

            break;

        case VM_MSG_QUIT:

app_quitting = VM_TRUE;
sms_mode = VM_FALSE;

            if (input_editor != 0) {
                vm_editor_close(input_editor);
                input_editor = 0;
            }

            if (editor_buffer) {
                vm_free(editor_buffer);
                editor_buffer = NULL;

                editor_buffer_bytes = 0;
                editor_text_words = 0;
            }

            if (qr_page_offset) {
                vm_free(qr_page_offset);
                qr_page_offset = NULL;
                qr_page_capacity = 0;
            }

            qr_free_cache();

if (!sms_read_pending)
{
    sms_free_message();
}


            if (layer_hdl[0] != -1) {
                vm_graphic_delete_layer(layer_hdl[0]);
                layer_hdl[0] = -1;
            }

            vm_graphic_reset_clip();

            break;
    }
}

void mre_draw_white_rectangle(void) {
    buffer = vm_graphic_get_layer_buffer(layer_hdl[0]);
    vm_graphic_fill_rect(buffer, 0, 0, sw, sw, VM_COLOR_WHITE, VM_COLOR_WHITE);
    vm_graphic_flush_layer(layer_hdl, 1);
}

void create_app_txt_filename(VMWSTR text, VMSTR extt) {
    VMWCHAR fullPath[100];
    VMWCHAR appName[100];
    VMWCHAR wfile_extension[8];

    vm_get_exec_filename(fullPath);
    vm_get_filename(fullPath, appName);
    vm_ascii_to_ucs2(wfile_extension, 8, extt);
    vm_wstrncpy(text, appName, vm_wstrlen(appName) - 3);
    vm_wstrcat(text, wfile_extension);
}

void create_auto_filename(VMWSTR text, VMSTR extt) {
    struct vm_time_t curr_time;
    VMCHAR fAutoFileName[100];

    vm_get_time(&curr_time);
    sprintf(fAutoFileName, "%02d%02d%02d%02d%02d.%s", curr_time.mon,
            curr_time.day, curr_time.hour, curr_time.min, curr_time.sec, extt);
    vm_ascii_to_ucs2(text, (strlen(fAutoFileName) + 1) * 2, fAutoFileName);
}

void create_auto_full_path_name(VMWSTR result, VMWSTR fname) {
    VMINT drv;
    VMCHAR fAutoFileName[100];
    VMWCHAR wAutoFileName[100];

    if ((drv = vm_get_removable_driver()) < 0) {
        drv = vm_get_system_driver();
    }

    sprintf(fAutoFileName, "%c:\\", drv);
    vm_ascii_to_ucs2(wAutoFileName, (strlen(fAutoFileName) + 1) * 2,
                     fAutoFileName);
    vm_wstrcat(wAutoFileName, fname);
    vm_wstrcpy(result, wAutoFileName);
}

static int getAlphanumeric(char c) {
    if (c >= '0' && c <= '9') {
        return (c - '0');
    }
    if (c >= 'A' && c <= 'Z') {
        return (c - 'A' + 10);
    }

    switch (c) {
        case ' ':
            return 36;
        case '$':
            return 37;
        case '%':
            return 38;
        case '*':
            return 39;
        case '+':
            return 40;
        case '-':
            return 41;
        case '.':
            return 42;
        case '/':
            return 43;
        case ':':
            return 44;
    }

    return -1;
}

static bool isAlphanumeric(const char* text, int length) {
    while (length != 0) {
        if (getAlphanumeric(text[--length]) == -1) {
            return false;
        }
    }
    return true;
}

static bool isNumeric(const char* text, int length) {
    while (length != 0) {
        char c = text[--length];
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

void mre_draw_black_rectangle(void) {
    buffer = vm_graphic_get_layer_buffer(layer_hdl[0]);
    vm_graphic_fill_rect(buffer, 0, 0, vm_graphic_get_screen_width(),
                         vm_graphic_get_screen_height(), VM_COLOR_BLACK,
                         VM_COLOR_BLACK);
    vm_graphic_flush_layer(layer_hdl, 1);
}

static void qr_update_center_label(void)
{
    VMCHAR label[32];

    if (sms_mode)
        return;

    if (editor_text_words == 0)
    {
        strcpy(label, "SMS");
    }
    else if (qr_pages > 1)
    {
        sprintf(
            label,
            "%d/%d",
            qr_page + 1,
            qr_pages
        );
    }
    else
    {
        sprintf(label, "V%d", qVersion);
    }

    vm_ascii_to_ucs2(
        center_label,
        sizeof(center_label),
        label
    );

    if (input_editor != 0 && !history_visible)
    {
        vm_editor_set_softkey(
            input_editor,
            center_label,
            VM_CENTER_SOFTKEY,
            func_center_key
        );

        vm_editor_redraw_ime_screen();
    }
}

void full_size(void) {
    if (input_editor == 0) return;

    resizing_editor = VM_TRUE;
    history_visible = VM_TRUE;

    vm_editor_set_softkey(input_editor, (VMUWSTR)left_label1, VM_LEFT_SOFTKEY,
                          func_left_key);  // Back
    vm_editor_set_softkey(input_editor, (VMUWSTR)center_label1,
                          VM_CENTER_SOFTKEY, func_center_key);
    vm_editor_set_pos(input_editor, 0, 0);
    vm_editor_set_size(input_editor, sw, sh - vm_editor_get_softkey_height());
    resizing_editor = VM_FALSE;
    vm_editor_redraw_ime_screen();
    vm_editor_show(input_editor);
}

void smoll_size(void) {
    if (input_editor == 0) return;

    resizing_editor = VM_TRUE;
    history_visible = VM_FALSE;

    vm_editor_set_softkey(input_editor, (VMUWSTR)left_label, VM_LEFT_SOFTKEY,
                          func_left_key);  // History
    vm_editor_set_softkey(input_editor, (VMUWSTR)center_label,
                          VM_CENTER_SOFTKEY, func_center_key);  // V4
    vm_editor_set_pos(input_editor, 0, sw);

    vm_editor_set_size(input_editor, sw, input_h);

    resizing_editor = VM_FALSE;

if (sms_mode)
{
    sms_update_center_label();
}
else
{
    qr_update_center_label();
}

    /*
     * Redraw the current QR page.
     * Do not recalculate pagination.
     */

    qr_draw_cached_page();
    vm_editor_redraw_ime_screen();
    vm_editor_show(input_editor);
}

void func_left_key(void) {
    if (history_visible)
        smoll_size();
    else
        full_size();
}

VMUINT32 ime_cb(VMINT32 h, vm_editor_message_struct_p m) {
    if (!m) return 0;

    switch (m->message_id) {
        case VM_EDITOR_MESSAGE_ACTIVATE:
        case VM_EDITOR_MESSAGE_DEACTIVATE:
        case VM_EDITOR_MESSAGE_REDRAW_FLOATING_UI:
        case VM_EDITOR_MESSAGE_REDRAW_IMUI_RECTANGLE:
            break;

        default:
            break;
    }

    return 0;
}

// void change_label_name(void) { vm_exit_app(); }

//void change_label_name(void) { vm_selector_run(0, 0, file_selector_callback); }

void change_label_name(void)
{
    if (sms_read_pending)
        return;

    vm_selector_run(
        0,
        0,
        file_selector_callback
    );
}

static void qr_free_cache(void) {
    if (cached_qrcode_data) {
        vm_free(cached_qrcode_data);
        cached_qrcode_data = NULL;
    }

    if (cached_qrcode) {
        vm_free(cached_qrcode);
        cached_qrcode = NULL;
    }

    qr_cache_valid = VM_FALSE;
}

void qr_generate_current_page(void) {
    size_t data_size;

    qr_free_cache();

    if (qr_pages == 0 || qr_page_text[0] == '\0') return;

    cached_qrcode = vm_calloc(sizeof(QRCode));

    if (!cached_qrcode) return;

    data_size = qrcode_getBufferSize(qVersion);

    cached_qrcode_data = vm_calloc(data_size);

    if (!cached_qrcode_data) {
        qr_free_cache();
        return;
    }

    VMINT result = qrcode_initText(cached_qrcode, cached_qrcode_data, qVersion,
                                   ECC_LOW, qr_page_text);

    if (result < 0) {
        qr_free_cache();
        return;
    }

    qr_cache_valid = VM_TRUE;
}

void qr_draw_cached_page(void) {
    VMINT x, y;
    VMINT x0, y0, x1, y1;
    VMINT qr_x, qr_y;
    VMINT qr_pixels;
    VMINT size;

    VMUINT8* layer_buffer;

    if (history_visible || layer_hdl[0] == -1) return;

    layer_buffer = vm_graphic_get_layer_buffer(layer_hdl[0]);

    if (!layer_buffer) return;

    vm_graphic_fill_rect(layer_buffer, 0, 0, sw, sw, VM_COLOR_WHITE,
                         VM_COLOR_WHITE);

    if (!qr_cache_valid || !cached_qrcode) {
        vm_graphic_flush_layer(layer_hdl, 1);
        return;
    }

    size = cached_qrcode->size;

    /*
     * Use almost the entire square display area.
     * Leave a small border.
     */
    qr_pixels = sw - 8;

    if (qr_pixels < size) qr_pixels = size;

    qr_x = (sw - qr_pixels) / 2;
    qr_y = (sw - qr_pixels) / 2;

    for (y = 0; y < size; y++) {
        y0 = qr_y + (y * qr_pixels) / size;
        y1 = qr_y + ((y + 1) * qr_pixels) / size;

        for (x = 0; x < size; x++) {
            if (!qrcode_getModule(cached_qrcode, x, y)) continue;

            x0 = qr_x + (x * qr_pixels) / size;
            x1 = qr_x + ((x + 1) * qr_pixels) / size;

            vm_graphic_fill_rect(layer_buffer, x0, y0, x1 - x0, y1 - y0,
                                 VM_COLOR_BLACK, VM_COLOR_BLACK);
        }
    }

    vm_graphic_flush_layer(layer_hdl, 1);
}

static VMINT file_selector_callback(VMWCHAR* filepath, VMINT wlen) {
    VMINT result;

    if (!filepath) return -1;

    result = load_text_file(filepath);

    return result;
}

static VMINT load_text_file(VMWSTR filepath) {
    VMFILE fh;
    VMINT result = 0;

    VMUINT nread = 0;

    VMUINT8 read_buf[READ_CHUNK_BYTES + 4];

    VMINT available = 0;
    VMINT pos;

    VMUINT32 cp;
    VMINT consumed;

    VMWCHAR* new_buffer = NULL;
    VMINT new_capacity = 0;
    VMINT new_length = 0;

    VMWCHAR* old_buffer;

    if (!filepath) return -1;

    fh = vm_file_open(filepath, MODE_READ, TRUE);

    if (fh < 0) return -2;

    /*
     * Read file incrementally.
     */
    while (1) {
        nread = 0;

        result =
            vm_file_read(fh, read_buf + available, READ_CHUNK_BYTES, &nread);

        if (result < 0) {
            result = -3;
            break;
        }

        if (nread == 0) {
            if (available != 0)
                result = -4; /* Incomplete UTF-8 at EOF */
            else
                result = 0;

            break;
        }

        available += nread;
        pos = 0;

        while (pos < available) {
            consumed = utf8_decode_char(read_buf + pos, available - pos, &cp);

            if (consumed < 0) {
                result = -5;
                break;
            }

            if (consumed == 0) break; /* Wait for next chunk */

            if (cp > 0xFFFF || cp == 0) {
                result = -6;
                break;
            }

            if (append_to_temp_ucs2(&new_buffer, &new_capacity, &new_length,
                                    (VMWCHAR)cp) < 0) {
                result = -7;
                break;
            }

            pos += consumed;
        }

        if (result < 0) break;

        /*
         * Preserve incomplete UTF-8 bytes.
         */
        available -= pos;

        if (available > 0) {
            memmove(read_buf, read_buf + pos, available);
        }
    }

    vm_file_close(fh);

    if (result < 0) {
        if (new_buffer) vm_free(new_buffer);

        return result;
    }

    /*
     * Ensure even an empty file has a valid buffer.
     */
    if (!new_buffer) {
        new_buffer = (VMWCHAR*)vm_malloc(INITIAL_UCS2_BYTES);

        if (!new_buffer) return -8;

        new_buffer[0] = 0;
        new_capacity = INITIAL_UCS2_BYTES;
    }

    /*
     * Close editor before replacing its backing buffer.
     */
    if (input_editor != 0) {
        vm_editor_deactivate(input_editor);
        vm_editor_close(input_editor);
        input_editor = 0;
    }

    /*
     * Install successfully loaded text.
     */

old_buffer = editor_buffer;

editor_buffer = new_buffer;
editor_buffer_bytes = new_capacity;
editor_text_words = new_length;

if (old_buffer)
    vm_free(old_buffer);

file_text_loaded = VM_TRUE;

/*
 * Exit SMS mode after successfully loading a file.
 */
sms_mode = VM_FALSE;
sms_count = 0;
sms_index = 0;

/*
 * Recalculate QR pagination.
 */
if (qr_update_pages() >= 0)
{
    if (qr_pages == 0)
    {
        qr_free_cache();
        qr_page_text[0] = '\0';
    }
    else if (qr_prepare_page() >= 0)
    {
        qr_generate_current_page();
    }
    else
    {
        qr_free_cache();
    }

    qr_update_center_label();
}

return new_length;

}

static VMINT ensure_editor_capacity(VMINT needed_bytes) {
    VMINT new_bytes;
    void* p;

    if (needed_bytes <= editor_buffer_bytes) return 0;

    if (needed_bytes > MAX_UCS2_BYTES) return -1;

    new_bytes =
        editor_buffer_bytes ? editor_buffer_bytes * 2 : INITIAL_UCS2_BYTES;

    while (new_bytes < needed_bytes) {
        new_bytes *= 2;

        if (new_bytes > MAX_UCS2_BYTES) {
            new_bytes = MAX_UCS2_BYTES;
            break;
        }
    }

    if (new_bytes < needed_bytes) return -1;

    if (editor_buffer == NULL) {
        p = vm_malloc(new_bytes);
    } else {
        p = vm_realloc(editor_buffer, new_bytes);
    }

    if (!p) return -1;

    editor_buffer = (VMUWSTR)p;
    editor_buffer_bytes = new_bytes;

    return 0;
}

static VMINT append_editor_ucs2(VMWSTR text, VMINT words) {
    VMINT needed_bytes;

    if (!text || words <= 0) return 0;

    if (editor_text_words > (MAX_UCS2_BYTES / sizeof(VMWCHAR)) - words - 1)
        return -1;

    needed_bytes = (editor_text_words + words + 1) * sizeof(VMWCHAR);

    if (ensure_editor_capacity(needed_bytes) < 0) return -1;

    memcpy(editor_buffer + editor_text_words, text, words * sizeof(VMWCHAR));

    editor_text_words += words;

    editor_buffer[editor_text_words] = 0;

    return 0;
}

static VMINT qr_ensure_page_capacity(VMINT needed) {
    VMINT new_capacity;
    void* p;

    if (needed <= qr_page_capacity) return 0;

    if (needed <= 0) return -1;

    new_capacity = qr_page_capacity ? qr_page_capacity : 32;

    while (new_capacity < needed) {
        if (new_capacity > 32768) return -1;

        new_capacity *= 2;
    }

    if (qr_page_offset == NULL) {
        p = vm_malloc(new_capacity * sizeof(VMINT));
    } else {
        p = vm_realloc(qr_page_offset, new_capacity * sizeof(VMINT));
    }

    if (!p) return -1;

    qr_page_offset = (VMINT*)p;
    qr_page_capacity = new_capacity;

    return 0;
}

static VMINT qr_encode_ucs2_char(VMWCHAR ch, VMCHAR* out) {
    VMUINT32 c = (VMUINT32)ch;

    if (c >= 0xD800 && c <= 0xDFFF) return -1;

    if (c < 0x80) {
        out[0] = (VMCHAR)c;
        return 1;
    }

    if (c < 0x800) {
        out[0] = (VMCHAR)(0xC0 | (c >> 6));
        out[1] = (VMCHAR)(0x80 | (c & 0x3F));

        return 2;
    }

    out[0] = (VMCHAR)(0xE0 | (c >> 12));
    out[1] = (VMCHAR)(0x80 | ((c >> 6) & 0x3F));
    out[2] = (VMCHAR)(0x80 | (c & 0x3F));

    return 3;
}

static VMINT qr_update_pages(void) {
    VMINT pos = 0;
    VMINT page_bytes = 0;
    VMINT char_bytes;
    VMINT page_limit;
    VMCHAR encoded[4];

    qr_pages = 0;
    qr_page = 0;
    qr_pagination_valid = VM_FALSE;

    if (!editor_buffer) return -1;

    if (editor_text_words < 0 ||
        editor_text_words >= editor_buffer_bytes / sizeof(VMWCHAR)) {
        return -1;
    }

    if (qr_select_version() < 0) return -1;

    if (qVersion == 4)
        page_limit = qr_v4_limit;
    else if (qVersion == 9)
        page_limit = qr_v9_limit;
    else
        page_limit = qr_v12_limit;

    if (editor_text_words <= 0) {
        qr_pagination_valid = VM_TRUE;
        return 0;
    }

    if (qr_ensure_page_capacity(1) < 0) return -2;

    qr_page_offset[0] = 0;
    qr_pages = 1;

    while (pos < editor_text_words) {
        if (qr_text_mode == QR_MODE_BYTE) {
            char_bytes = qr_encode_ucs2_char(editor_buffer[pos], encoded);
        } else {
            char_bytes = 1;
        }

        if (char_bytes <= 0) return -3;

        if (page_bytes + char_bytes > page_limit) {
            if (qr_ensure_page_capacity(qr_pages + 1) < 0) return -4;

            qr_page_offset[qr_pages] = pos;

            qr_pages++;
            page_bytes = 0;
        }

        page_bytes += char_bytes;
        pos++;
    }

    qr_pagination_valid = VM_TRUE;

    return qr_pages;
}

static VMINT qr_prepare_page(void) {
    VMINT start;
    VMINT end;
    VMINT pos;
    VMINT out_pos = 0;
    VMINT char_bytes;

    VMCHAR encoded[4];

    qr_page_text[0] = '\0';

    if (!qr_pagination_valid) return -1;

    if (qr_pages <= 0 || qr_page < 0 || qr_page >= qr_pages) return -2;

    start = qr_page_offset[qr_page];

    if (qr_page + 1 < qr_pages)
        end = qr_page_offset[qr_page + 1];
    else
        end = editor_text_words;

    for (pos = start; pos < end; pos++) {
        char_bytes = qr_encode_ucs2_char(editor_buffer[pos], encoded);

        if (char_bytes <= 0) return -3;

        if (out_pos + char_bytes > QR_MAX_CHUNK) return -4;

        memcpy(qr_page_text + out_pos, encoded, char_bytes);

        out_pos += char_bytes;
    }

    qr_page_text[out_pos] = '\0';

    return out_pos;
}

void my_vm_update_text_funcptr_cb(VMUINT8* text, VMUINT8* cursor,
                                  VMINT32 text_length) {
    VMINT result;

    if (resizing_editor || loading_file) return;

    if (!text || text_length < 0) return;

    /*
     * Synchronize current editor length.
     */
    editor_text_words = text_length;

/*
 * Exit SMS mode when the user deletes all text.
 */
if (sms_mode && editor_text_words == 0)
{
    sms_leave_mode();
}


    result = qr_update_pages();

    if (result < 0) return;

    if (qr_pages == 0) {
        qr_free_cache();
        qr_page_text[0] = '\0';

        if (!history_visible) qr_draw_cached_page();

        qr_update_center_label();
        return;
    }

    result = qr_prepare_page();

    if (result < 0) {
        qr_free_cache();

        if (!history_visible) qr_draw_cached_page();

        qr_update_center_label();
        return;
    }

    /*
     * Generate QR.
     */
    qr_generate_current_page();

    if (!history_visible) qr_draw_cached_page();

    qr_update_center_label();
}

void func_center_key(void)
{
    /*
     * History mode:
     * Save text.
     */
    if (history_visible)
    {
        save_history();
        return;
    }

    /*
     * SMS mode:
     * Read next older SMS.
     */
    if (sms_mode)
    {
        sms_next_message();
        return;
    }

    /*
     * Normal mode, empty editor:
     * Start SMS browsing.
     */
    if (editor_text_words == 0)
    {
        sms_start_mode();
        return;
    }

    /*
     * Normal QR mode:
     * Next QR page.
     */
    if (qr_pages <= 1)
        return;

    qr_page++;

    if (qr_page >= qr_pages)
        qr_page = 0;

    if (qr_prepare_page() < 0)
        return;

    qr_generate_current_page();
    qr_draw_cached_page();

    qr_update_center_label();
}

static VMINT qr_get_utf8_length(void) {
    VMINT i;
    VMINT total = 0;
    VMCHAR encoded[4];
    VMINT n;

    if (!editor_buffer) return -1;

    for (i = 0; i < editor_text_words; i++) {
        n = qr_encode_ucs2_char(editor_buffer[i], encoded);

        if (n <= 0) return -1;

        total += n;
    }

    return total;
}

static VMINT qr_select_version(void) {
    VMINT text_length;

    if (!editor_buffer) return -1;

    qr_text_mode = qr_detect_text_mode();

    switch (qr_text_mode) {
        case QR_MODE_NUMERIC:
            qr_v4_limit = QR_V4_NUM_MAX;
            qr_v9_limit = QR_V9_NUM_MAX;
            qr_v12_limit = QR_V12_NUM_MAX;

            text_length = editor_text_words;
            break;

        case QR_MODE_ALPHANUMERIC:
            qr_v4_limit = QR_V4_ALNUM_MAX;
            qr_v9_limit = QR_V9_ALNUM_MAX;
            qr_v12_limit = QR_V12_ALNUM_MAX;

            text_length = editor_text_words;
            break;

        default:
            qr_v4_limit = QR_V4_BYTE_MAX;
            qr_v9_limit = QR_V9_BYTE_MAX;
            qr_v12_limit = QR_V12_BYTE_MAX;

            text_length = qr_get_utf8_length();
            break;
    }

    if (text_length < 0) return -1;

    //    if (text_length <= qr_v4_limit) //??????????????????????
//    if (text_length <= 50)
//        qVersion = 4;
//    else if (text_length <= qr_v9_limit)
//        qVersion = 9;
//    else
//        qVersion = 12;


if (text_length <= qr_v4_limit)
    qVersion = 4;
else if (text_length <= qr_v9_limit)
    qVersion = 9;
else
    qVersion = 12;

    return 0;
}

static VMINT save_history_to_utf8_chunked(VMWSTR outfile_path) {
    VMFILE fh;
    VMINT pos;
    VMINT n;
    VMINT out_len = 0;
    VMINT result = 0;

    VMUINT written;

    VMCHAR out_utf8[1024];
    VMCHAR encoded[4];

    if (!outfile_path || !editor_buffer) return -1;

    /*
     * Synchronize current editor contents.
     */
    if (input_editor != 0) {
        vm_editor_get_text(input_editor, editor_buffer, editor_buffer_bytes);
    }

    editor_text_words = vm_wstrlen(editor_buffer);

    if (editor_text_words <= 0) return -2;

    /*
     * Create output file.
     */
    fh = vm_file_open(outfile_path, MODE_CREATE_ALWAYS_WRITE, FALSE);

    if (fh < 0) return -3;

    /*
     * Convert UCS2 characters directly to UTF-8.
     */
    for (pos = 0; pos < editor_text_words; pos++) {
        n = qr_encode_ucs2_char(editor_buffer[pos], encoded);

        if (n <= 0) {
            result = -4;
            break;
        }

        /*
         * Flush output buffer before it becomes full.
         */
        if (out_len + n > sizeof(out_utf8)) {
            written = 0;

            result = vm_file_write(fh, out_utf8, out_len, &written);

            if (result < 0 || written != (VMUINT)out_len) {
                result = -5;
                break;
            }

            out_len = 0;
        }

        memcpy(out_utf8 + out_len, encoded, n);

        out_len += n;
    }

    /*
     * Write remaining bytes.
     */
    if (result >= 0 && out_len > 0) {
        written = 0;

        result = vm_file_write(fh, out_utf8, out_len, &written);

        if (result < 0 || written != (VMUINT)out_len) result = -6;
    }

    vm_file_close(fh);

    return (result < 0) ? result : 0;
}

void save_history(void) {
    VMINT result;

    if (!editor_buffer) return;

    create_auto_filename1(outfile);

    result = save_history_to_utf8_chunked(outfile);

    if (result == 0) {
        /*
         * File saved successfully.
         */
    } else {
        /*
         * File saving failed.
         */
    }
}

void create_auto_filename1(VMWSTR text) {
    VMINT drv;
    VMCHAR fAutoFileName[100] = {0};
    VMCHAR fData_text[100] = {0};
    struct vm_time_t curr_time;

    vm_get_time(&curr_time);

    if ((drv = vm_get_removable_driver()) < 0) {
        drv = vm_get_system_driver();
    }

    sprintf(fAutoFileName, "%c:\\", drv);
    sprintf(fData_text, "%02d%02d%02d%02d%02d.txt", curr_time.mon,
            curr_time.day, curr_time.hour, curr_time.min, curr_time.sec);
    strcat(fAutoFileName, fData_text);
    vm_ascii_to_ucs2(text, (strlen(fAutoFileName) + 1) * 2, fAutoFileName);
}

static QR_TEXT_MODE qr_detect_text_mode(void) {
    VMINT i;
    VMBOOL numeric = VM_TRUE;
    VMBOOL alphanumeric = VM_TRUE;

    for (i = 0; i < editor_text_words; i++) {
        VMWCHAR c = editor_buffer[i];

        if (c < '0' || c > '9') numeric = VM_FALSE;

        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || c == ' ' ||
              c == '$' || c == '%' || c == '*' || c == '+' || c == '-' ||
              c == '.' || c == '/' || c == ':')) {
            alphanumeric = VM_FALSE;
        }

        if (!numeric && !alphanumeric) return QR_MODE_BYTE;
    }

    if (numeric) return QR_MODE_NUMERIC;

    if (alphanumeric) return QR_MODE_ALPHANUMERIC;

    return QR_MODE_BYTE;
}

static VMINT utf8_sequence_length(VMUINT8 first) {
    if (first < 0x80) return 1;

    if (first >= 0xC2 && first <= 0xDF) return 2;

    if (first >= 0xE0 && first <= 0xEF) return 3;

    if (first >= 0xF0 && first <= 0xF4) return 4;

    return -1;
}

static VMINT utf8_decode_char(const VMUINT8* src, VMINT available,
                              VMUINT32* codepoint) {
    VMINT length;
    VMUINT32 cp;
    VMINT i;

    if (!src || !codepoint || available <= 0) return -1;

    length = utf8_sequence_length(src[0]);

    if (length < 0) return -1;

    if (available < length) return 0; /* Incomplete sequence */

    if (length == 1) {
        *codepoint = src[0];
        return 1;
    }

    for (i = 1; i < length; i++) {
        if ((src[i] & 0xC0) != 0x80) return -1;
    }

    if (length == 2) {
        cp = ((VMUINT32)(src[0] & 0x1F) << 6) | (src[1] & 0x3F);

        if (cp < 0x80) return -1;
    } else if (length == 3) {
        cp = ((VMUINT32)(src[0] & 0x0F) << 12) |
             ((VMUINT32)(src[1] & 0x3F) << 6) | (src[2] & 0x3F);

        if (cp < 0x800) return -1;

        if (cp >= 0xD800 && cp <= 0xDFFF) return -1;
    } else {
        cp = ((VMUINT32)(src[0] & 0x07) << 18) |
             ((VMUINT32)(src[1] & 0x3F) << 12) |
             ((VMUINT32)(src[2] & 0x3F) << 6) | (src[3] & 0x3F);

        if (cp < 0x10000 || cp > 0x10FFFF) return -1;
    }

    *codepoint = cp;

    return length;
}

static VMINT append_to_temp_ucs2(VMWCHAR** buf, VMINT* capacity, VMINT* length,
                                 VMWCHAR ch) {
    VMINT needed;
    VMINT new_capacity;
    void* p;

    if (!buf || !capacity || !length) return -1;

    needed = (*length + 2) * sizeof(VMWCHAR);

    if (needed > MAX_UCS2_BYTES) return -1;

    if (needed > *capacity) {
        new_capacity = *capacity ? *capacity * 2 : INITIAL_UCS2_BYTES;

        while (new_capacity < needed) {
            new_capacity *= 2;

            if (new_capacity > MAX_UCS2_BYTES) {
                new_capacity = MAX_UCS2_BYTES;
                break;
            }
        }

        if (new_capacity < needed) return -1;

        if (*buf == NULL)
            p = vm_malloc(new_capacity);
        else
            p = vm_realloc(*buf, new_capacity);

        if (!p) return -1;

        *buf = (VMWCHAR*)p;
        *capacity = new_capacity;
    }

    (*buf)[*length] = ch;
    (*length)++;
    (*buf)[*length] = 0;

    return 0;
}

static void sms_free_message(void)
{
    if (sms_message_data)
    {
        if (sms_message_data->content_buff)
        {
            vm_free(sms_message_data->content_buff);
            sms_message_data->content_buff = NULL;
        }

        vm_free(sms_message_data);
        sms_message_data = NULL;
    }
}

static void sms_read_current(void)
{
    VMINT msg_id;
    VMINT result;

    if (!sms_mode || sms_read_pending)
        return;

    if (sms_count <= 0)
        return;

    sms_message_data =
        (vm_sms_msg_data_t *)vm_malloc(
            sizeof(vm_sms_msg_data_t)
        );

    if (!sms_message_data)
        return;

    memset(
        sms_message_data,
        0,
        sizeof(vm_sms_msg_data_t)
    );

//    sms_message_data->content_buff =
//        (VMINT8 *)vm_malloc(2048);

sms_message_data->content_buff =
    (VMINT8 *)vm_malloc(SMS_CONTENT_BUFFER_BYTES);

    if (!sms_message_data->content_buff)
    {
        sms_free_message();
        return;
    }

//    memset(
//        sms_message_data->content_buff,
//        0,
//        2048
//    );


memset(
    sms_message_data->content_buff,
    0,
    SMS_CONTENT_BUFFER_BYTES
);

//    sms_message_data->content_buff_size = 2048;

sms_message_data->content_buff_size =
    SMS_CONTENT_BUFFER_BYTES;

//    msg_id = vm_sms_get_msg_id(
//        VM_SMS_BOX_INBOX,
//        sms_index
//    );

msg_id = vm_sms_get_msg_id(
    VM_SMS_BOX_INBOX,
    sms_count - 1 - sms_index
);

    if (msg_id < 0)
    {
        sms_free_message();
        return;
    }

    sms_read_pending = VM_TRUE;

    result = vm_sms_read_msg(
        (VMUINT16)msg_id,
        0,
        sms_message_data,
        sms_read_callback,
        NULL
    );

    if (result != VM_SMS_REQ_NO_ERROR &&
        result != VM_SMS_REQ_CALLBACK_REGISTERED)
    {
        sms_read_pending = VM_FALSE;
        sms_free_message();
    }
}

//static void sms_start_mode(void)
//{
//    if (sms_read_pending)
//        return;

//    sms_count = vm_sms_get_box_size(
//        VM_SMS_BOX_INBOX
//    );

//    if (sms_count <= 0)
//        return;

//    sms_mode = VM_TRUE;

    /*
     * Follow the ordering used in your old qrgp.c.
     */
//    sms_index = sms_count - 1;

//    sms_read_current();
//}

static void sms_start_mode(void)
{
    if (sms_read_pending)
        return;

    sms_count = vm_sms_get_box_size(VM_SMS_BOX_INBOX);

    if (sms_count <= 0)
        return;

    sms_mode = VM_TRUE;

    sms_index = sms_count - 1;

    sms_read_current();
}

//static void sms_next_message(void)
//{
//    if (!sms_mode || sms_read_pending)
//        return;

//    sms_index--;

//    if (sms_index < 0)
//        sms_index = sms_count - 1;

//    sms_read_current();
//}

static void sms_next_message(void)
{
    if (!sms_mode || sms_read_pending)
        return;

    sms_index--;

    if (sms_index < 0)
        sms_index = sms_count - 1;

    sms_read_current();
}

//static void sms_leave_mode(void)
//{
//    sms_mode = VM_FALSE;
//    sms_count = 0;
//    sms_index = 0;

//    sms_update_center_label();
//}

static void sms_leave_mode(void)
{
    sms_mode = VM_FALSE;
    sms_count = 0;
    sms_index = 0;
}

//static void sms_update_center_label(void)
//{
//    VMCHAR label[32];

//    if (!sms_mode)
//    {
//        qr_update_center_label();
//        return;
//    }

//    sprintf(
//        label,
//        "%d/%d",
//        sms_count - sms_index,
//        sms_count
//    );

//    vm_ascii_to_ucs2(
//        center_label,
//        sizeof(center_label),
//        label
//    );

//    if (input_editor != 0 && !history_visible)
//    {
//        vm_editor_set_softkey(
//            input_editor,
//            center_label,
//            VM_CENTER_SOFTKEY,
//            func_center_key
//        );
//
//        vm_editor_redraw_ime_screen();
//    }
//}

static void sms_update_center_label(void)
{
    VMCHAR label[32];

    if (!sms_mode)
    {
        qr_update_center_label();
        return;
    }

sprintf(
    label,
    "%d/%d",
    sms_index + 1,
    sms_count
);

    vm_ascii_to_ucs2(
        center_label,
        sizeof(center_label),
        label
    );

    if (input_editor != 0 && !history_visible)
    {
        vm_editor_set_softkey(
            input_editor,
            center_label,
            VM_CENTER_SOFTKEY,
            func_center_key
        );

        vm_editor_redraw_ime_screen();
    }
}

static void sms_read_callback(
    vm_sms_callback_t *callback_data)
{
    VMWCHAR *sms_text;
    VMINT words;

VMINT max_words;
VMINT i;

    if (!callback_data)
    {
        sms_read_pending = VM_FALSE;
        sms_free_message();
        return;
    }

    if (callback_data->result != 1 ||
        callback_data->cause != VM_SMS_CAUSE_NO_ERROR ||
        callback_data->action != VM_SMS_ACTION_READ)
    {
        sms_read_pending = VM_FALSE;
        sms_free_message();
        return;
    }

if (app_quitting)
{
    sms_read_pending = VM_FALSE;
    sms_free_message();
    return;
}

    if (!sms_message_data ||
        !sms_message_data->content_buff)
    {
        sms_read_pending = VM_FALSE;
        sms_free_message();
        return;
    }


if (!sms_mode)
{
    sms_read_pending = VM_FALSE;
    sms_free_message();
    return;
}


//    sms_text = (VMWCHAR *)
//        sms_message_data->content_buff;

//    words = vm_wstrlen(sms_text);




sms_text = (VMWCHAR *)
    sms_message_data->content_buff;

//max_words =
//    sms_message_data->content_buff_size /
//    sizeof(VMWCHAR);

max_words = SMS_CONTENT_BUFFER_BYTES / sizeof(VMWCHAR);

for (i = 0; i < max_words; i++)
{
    if (sms_text[i] == 0)
        break;
}

if (i >= max_words)
{
    sms_read_pending = VM_FALSE;
    sms_free_message();
    return;
}

words = i;

    if ((words + 1) * sizeof(VMWCHAR) >
        editor_buffer_bytes)
    {
        sms_read_pending = VM_FALSE;
        sms_free_message();
        return;
    }

    /*
     * Copy SMS text into the QR editor buffer.
     */
    loading_file = VM_TRUE;

    memcpy(
        editor_buffer,
        sms_text,
        (words + 1) * sizeof(VMWCHAR)
    );

    editor_text_words = words;

    if (input_editor != 0)
    {
        vm_editor_set_text(
            input_editor,
            editor_buffer,
            editor_buffer_bytes
        );
    }

    loading_file = VM_FALSE;

    /*
     * Generate QR for the SMS.
     */
    if (qr_update_pages() >= 0)
    {
        if (qr_pages > 0 &&
            qr_prepare_page() >= 0)
        {
            qr_generate_current_page();

            if (!history_visible)
                qr_draw_cached_page();
        }
        else
        {
            qr_free_cache();

            if (!history_visible)
                qr_draw_cached_page();
        }
    }

    sms_read_pending = VM_FALSE;

    sms_free_message();

    sms_update_center_label();

    if (input_editor != 0)
    {
        vm_editor_redraw_ime_screen();
        vm_editor_show(input_editor);
    }
}

