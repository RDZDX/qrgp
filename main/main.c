#include "qrgp.h"

VMUINT8* buffer;
VMWCHAR file_pathw[100];
VMINT qVersion = 9;

#define QR_MAX_VERSION 12
#define QR_MAX_CHUNK 367

static VMINT32 input_editor = 0;

static VMINT sw = 0;
static VMINT sh = 0;
static VMINT input_h = 0;

static VMBOOL history_visible = VM_FALSE;

#define INITIAL_UCS2_BYTES 4096
#define MAX_UCS2_BYTES (512 * 1024)
#define READ_CHUNK_BYTES 2048
#define VM_CHSET_DEST_BYTES 4096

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

//#define QR_MAX_CHUNK 367

static VMINT *qr_page_offset = NULL;

static VMINT qr_page = 0;
static VMINT qr_pages = 0;

static VMBOOL qr_pagination_valid = VM_FALSE;

static VMCHAR qr_page_text[QR_MAX_CHUNK + 1];
static VMBOOL resizing_editor = VM_FALSE;
static QRCode *cached_qrcode = NULL;
static uint8_t *cached_qrcode_data = NULL;
static VMBOOL qr_cache_valid = VM_FALSE;

static VMINT qr_page_capacity = 0;

static VMBOOL loading_file = VM_FALSE;
static VMBOOL file_text_loaded = VM_FALSE;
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
//static VMINT ucs2_utf8_required_bytes(const VMWCHAR* text, VMINT length);
//static VMBOOL utf8_validate(const VMCHAR* text);
//static VMINT utf8_char_length(const VMCHAR* text, VMINT remaining);
static VMINT qr_prepare_page(void);
static VMINT qr_update_pages(void);
static VMINT qr_encode_ucs2_char(VMWCHAR ch, VMCHAR *out);
static VMINT qr_ensure_page_capacity(VMINT needed);
static VMINT append_editor_ucs2(VMWSTR text, VMINT words);
static VMINT ensure_editor_capacity(VMINT needed_bytes);


void vm_main(void) {
    layer_hdl[0] = -1;

    vm_reg_sysevt_callback(handle_sysevt);
    sw = vm_graphic_get_screen_width();
    sh = vm_graphic_get_screen_height();
    input_h = sh - sw - vm_editor_get_softkey_height();

    if (input_h < 1) input_h = 1;

if (ensure_editor_capacity(INITIAL_UCS2_BYTES) < 0)
{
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
    vm_ascii_to_ucs2(center_label, sizeof(center_label), "OK");
    vm_ascii_to_ucs2(center_label1, sizeof(center_label1), "Save");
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

                input_editor = vm_editor_create(VM_EDITOR_MULTILINE, 0, sw, sw, input_h, editor_buffer,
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
                        vm_editor_set_size(input_editor, sw,
                                           sh - vm_editor_get_softkey_height());
                    }

                    vm_editor_activate(input_editor, VM_FALSE);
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
                    vm_editor_get_text(input_editor, editor_buffer, editor_buffer_bytes);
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

            if (input_editor != 0) {
                vm_editor_close(input_editor);
                input_editor = 0;
            }

if (editor_buffer)
{
    vm_free(editor_buffer);
    editor_buffer = NULL;

    editor_buffer_bytes = 0;
    editor_text_words = 0;
}

if (qr_page_offset)
{
    vm_free(qr_page_offset);
    qr_page_offset = NULL;
    qr_page_capacity = 0;
}


            qr_free_cache();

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

static void qr_update_center_label(void) {
    VMCHAR label[32];

    if (qr_pages > 0) {
        sprintf(label, "%d/%d", qr_page + 1, qr_pages);
    } else {
        strcpy(label, "0/0");
    }

    vm_ascii_to_ucs2(center_label, sizeof(center_label), label);

    if (input_editor != 0) {
        vm_editor_set_softkey(input_editor, center_label, VM_CENTER_SOFTKEY,
                              func_center_key);

        vm_editor_redraw_ime_screen();
    }
}

void full_size(void) {
    if (input_editor == 0) return;

    resizing_editor = VM_TRUE;
    history_visible = VM_TRUE;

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

    vm_editor_set_pos(input_editor, 0, sw);

    vm_editor_set_size(input_editor, sw, input_h);

    resizing_editor = VM_FALSE;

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

void change_label_name(void) { vm_selector_run(0, 0, file_selector_callback); }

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

    qVersion = 12;

    cached_qrcode = vm_calloc(sizeof(QRCode));

    if (!cached_qrcode) return;

    data_size = qrcode_getBufferSize(qVersion);

    cached_qrcode_data = vm_calloc(data_size);

    if (!cached_qrcode_data) {
        qr_free_cache();
        return;
    }

    qrcode_initText(cached_qrcode, cached_qrcode_data, qVersion, ECC_LOW,
                    qr_page_text);

    qr_cache_valid = VM_TRUE;
}

void qr_draw_cached_page(void) {
    VMINT x, y;
    VMINT module_size;
    VMINT qr_size;
    VMINT qr_x;
    VMINT qr_y;

    if (history_visible || layer_hdl[0] == -1) return;

    buffer = vm_graphic_get_layer_buffer(layer_hdl[0]);

    if (!buffer) return;

    vm_graphic_fill_rect(buffer, 0, 0, sw, sw, VM_COLOR_WHITE, VM_COLOR_WHITE);

    if (!qr_cache_valid || !cached_qrcode) {
        vm_graphic_flush_layer(layer_hdl, 1);
        return;
    }

    module_size = sw / (cached_qrcode->size + 8);

    if (module_size < 1) module_size = 1;

    qr_size = cached_qrcode->size * module_size;

    qr_x = (sw - qr_size) / 2;
    qr_y = (sw - qr_size) / 2;

    for (y = 0; y < cached_qrcode->size; y++) {
        for (x = 0; x < cached_qrcode->size; x++) {
            if (qrcode_getModule(cached_qrcode, x, y)) {
                vm_graphic_fill_rect(
                    buffer, qr_x + x * module_size, qr_y + y * module_size,
                    module_size, module_size, VM_COLOR_BLACK, VM_COLOR_BLACK);
            }
        }
    }

    vm_graphic_flush_layer(layer_hdl, 1);
}

//static VMINT utf8_char_length(const VMCHAR* text, VMINT remaining) {
//    VMUINT8 c;
//    VMINT length;
//    VMINT i;

//    if (!text || remaining <= 0) return 0;

//    c = (VMUINT8)text[0];

//    if (c < 0x80) return 1;

//    if (c >= 0xC2 && c <= 0xDF)
//        length = 2;
//    else if (c >= 0xE0 && c <= 0xEF)
//        length = 3;
//    else if (c >= 0xF0 && c <= 0xF4)
//        length = 4;
//    else
//        return 0;

//    if (length > remaining) return 0;

//    for (i = 1; i < length; i++) {
//        c = (VMUINT8)text[i];

//        if ((c & 0xC0) != 0x80) return 0;
//    }

//    /* Reject overlong encodings and invalid Unicode values. */
//    if (length == 3) {
//        VMUINT8 b1 = (VMUINT8)text[1];

//        if ((VMUINT8)text[0] == 0xE0 && b1 < 0xA0) return 0;

//        if ((VMUINT8)text[0] == 0xED && b1 >= 0xA0) return 0;
//    }

//    if (length == 4) {
//        VMUINT8 b1 = (VMUINT8)text[1];

//        if ((VMUINT8)text[0] == 0xF0 && b1 < 0x90) return 0;

//        if ((VMUINT8)text[0] == 0xF4 && b1 > 0x8F) return 0;
//    }

//    return length;
//}

//static VMBOOL utf8_validate(const VMCHAR* text) {
//    VMINT pos = 0;
//    VMINT length;

//    if (!text) return VM_FALSE;

//    length = strlen(text);

//    while (pos < length) {
//        VMINT n = utf8_char_length(text + pos, length - pos);

//        if (n <= 0) return VM_FALSE;

//        pos += n;
//    }

//    return VM_TRUE;
//}

//static VMINT ucs2_utf8_required_bytes(const VMWCHAR* text, VMINT length) {
//    VMINT i;
//    VMINT bytes = 1;

//    if (!text || length < 0) return -1;

//    for (i = 0; i < length; i++) {
//        VMUINT32 c = (VMUINT32)text[i];

        /*
         * Reject UTF-16 surrogate values.
         * UCS2 cannot represent these directly.
         */
//        if (c >= 0xD800 && c <= 0xDFFF) return -1;

//        if (c < 0x80)
//            bytes += 1;
//        else if (c < 0x800)
//            bytes += 2;
//        else
//            bytes += 3;

//        if (bytes > QR_TEXT_MAX) return -1;
//    }

//    return bytes;
//}

static VMINT file_selector_callback(VMWCHAR* filepath, VMINT wlen) {
    VMINT result;

    if (!filepath) return -1;

    result = load_text_file(filepath);

    return result;
}

static VMINT load_text_file(VMWSTR filepath)
{
    VMFILE fh;
    VMUINT nread;
    VMINT result;
    VMINT words;

    VMCHAR *read_buf;
    VMWCHAR *temp_ucs2;

    if (!filepath)
        return -1;

    fh = vm_file_open(filepath, MODE_READ, TRUE);

    if (fh < 0)
        return -2;

    read_buf = (VMCHAR *)vm_calloc(READ_CHUNK_BYTES + 8);

    temp_ucs2 = (VMWCHAR *)vm_calloc(VM_CHSET_DEST_BYTES + 8);

    if (!read_buf || !temp_ucs2)
    {
        if (read_buf)
            vm_free(read_buf);

        if (temp_ucs2)
            vm_free(temp_ucs2);

        vm_file_close(fh);

        return -3;
    }

    /*
     * Reset editor text.
     */
    editor_text_words = 0;
    editor_buffer[0] = 0;

    while (!vm_file_is_eof(fh))
    {
        nread = 0;

        result = vm_file_read(fh, read_buf, READ_CHUNK_BYTES, &nread);

        if (result < 0)
            break;

        if (nread == 0)
            break;

        read_buf[nread] = 0;

        memset(temp_ucs2, 0, VM_CHSET_DEST_BYTES + 8);

        result = vm_chset_convert(VM_CHSET_UTF8, VM_CHSET_UCS2, read_buf, (VMCHAR *)temp_ucs2, VM_CHSET_DEST_BYTES);

        if (result != VM_CHSET_CONVERT_SUCCESS)
            break;

        words = vm_wstrlen(temp_ucs2);

        if (append_editor_ucs2(temp_ucs2, words) < 0)
        {
            result = -4;
            break;
        }
    }

    vm_free(read_buf);
    vm_free(temp_ucs2);

    vm_file_close(fh);

    if (result < 0)
        return result;


editor_text_words = vm_wstrlen(editor_buffer);

if (qr_update_pages() >= 0)
{
    if (qr_prepare_page() >= 0)
    {
        qr_generate_current_page();

        if (!history_visible)
            qr_draw_cached_page();
    }

    qr_update_center_label();
}


    /*
     * Update editor.
     */
    if (input_editor != 0)
    {
        loading_file = VM_TRUE;

        vm_editor_set_text(input_editor, editor_buffer, editor_buffer_bytes);

        loading_file = VM_FALSE;

        vm_editor_redraw_ime_screen();
        vm_editor_show(input_editor);
    }

    return editor_text_words;
}

static VMINT ensure_editor_capacity(VMINT needed_bytes)
{
    VMINT new_bytes;
    void *p;

    if (needed_bytes <= editor_buffer_bytes)
        return 0;

    if (needed_bytes > MAX_UCS2_BYTES)
        return -1;

    new_bytes = editor_buffer_bytes ?
        editor_buffer_bytes * 2 :
        INITIAL_UCS2_BYTES;

    while (new_bytes < needed_bytes)
    {
        new_bytes *= 2;

        if (new_bytes > MAX_UCS2_BYTES)
        {
            new_bytes = MAX_UCS2_BYTES;
            break;
        }
    }

    if (new_bytes < needed_bytes)
        return -1;

    if (editor_buffer == NULL)
    {
        p = vm_malloc(new_bytes);
    }
    else
    {
        p = vm_realloc(editor_buffer, new_bytes);
    }

    if (!p)
        return -1;

    editor_buffer = (VMUWSTR)p;
    editor_buffer_bytes = new_bytes;

    return 0;
}

static VMINT append_editor_ucs2(VMWSTR text, VMINT words)
{
    VMINT needed_bytes;

    if (!text || words <= 0)
        return 0;

    if (editor_text_words > (MAX_UCS2_BYTES / sizeof(VMWCHAR)) - words - 1)
        return -1;

    needed_bytes =
        (editor_text_words + words + 1) *
        sizeof(VMWCHAR);

    if (ensure_editor_capacity(needed_bytes) < 0)
        return -1;

    memcpy(
        editor_buffer + editor_text_words,
        text,
        words * sizeof(VMWCHAR)
    );

    editor_text_words += words;

    editor_buffer[editor_text_words] = 0;

    return 0;
}

static VMINT qr_ensure_page_capacity(VMINT needed)
{
    VMINT new_capacity;
    void *p;

    if (needed <= qr_page_capacity)
        return 0;

    if (needed <= 0)
        return -1;

    new_capacity = qr_page_capacity ?
        qr_page_capacity : 32;

    while (new_capacity < needed)
    {
        if (new_capacity > 32768)
            return -1;

        new_capacity *= 2;
    }

    if (qr_page_offset == NULL)
    {
        p = vm_malloc(
            new_capacity * sizeof(VMINT)
        );
    }
    else
    {
        p = vm_realloc(
            qr_page_offset,
            new_capacity * sizeof(VMINT)
        );
    }

    if (!p)
        return -1;

    qr_page_offset = (VMINT *)p;
    qr_page_capacity = new_capacity;

    return 0;
}

static VMINT qr_encode_ucs2_char(VMWCHAR ch, VMCHAR *out)
{
    VMUINT32 c = (VMUINT32)ch;

    if (c >= 0xD800 && c <= 0xDFFF)
        return -1;

    if (c < 0x80)
    {
        out[0] = (VMCHAR)c;
        return 1;
    }

    if (c < 0x800)
    {
        out[0] = (VMCHAR)(0xC0 | (c >> 6));
        out[1] = (VMCHAR)(0x80 | (c & 0x3F));

        return 2;
    }

    out[0] = (VMCHAR)(0xE0 | (c >> 12));
    out[1] = (VMCHAR)(0x80 | ((c >> 6) & 0x3F));
    out[2] = (VMCHAR)(0x80 | (c & 0x3F));

    return 3;
}

static VMINT qr_update_pages(void)
{
    VMINT pos = 0;
    VMINT page_bytes = 0;
    VMINT char_bytes;
    VMCHAR encoded[4];

    qr_pages = 0;
    qr_page = 0;
    qr_pagination_valid = VM_FALSE;

    if (!editor_buffer)
        return -1;

if(editor_text_words < 0 || editor_text_words >= editor_buffer_bytes / sizeof(VMWCHAR))
{
    return -1;
}

    if (editor_text_words <= 0)
    {
        qr_pagination_valid = VM_TRUE;
        return 0;
    }

    if (qr_ensure_page_capacity(1) < 0)
        return -2;

    qr_page_offset[0] = 0;
    qr_pages = 1;

    while (pos < editor_text_words)
    {
        char_bytes = qr_encode_ucs2_char(
            editor_buffer[pos],
            encoded
        );

        if (char_bytes <= 0)
            return -3;

        if (page_bytes + char_bytes > QR_MAX_CHUNK)
        {
            if (qr_ensure_page_capacity(qr_pages + 1) < 0)
                return -4;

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

static VMINT qr_prepare_page(void)
{
    VMINT start;
    VMINT end;
    VMINT pos;
    VMINT out_pos = 0;
    VMINT char_bytes;

    VMCHAR encoded[4];

    qr_page_text[0] = '\0';

    if (!qr_pagination_valid)
        return -1;

    if (qr_pages <= 0 ||
        qr_page < 0 ||
        qr_page >= qr_pages)
        return -2;

    start = qr_page_offset[qr_page];

    if (qr_page + 1 < qr_pages)
        end = qr_page_offset[qr_page + 1];
    else
        end = editor_text_words;

    for (pos = start; pos < end; pos++)
    {
        char_bytes = qr_encode_ucs2_char(
            editor_buffer[pos],
            encoded
        );

        if (char_bytes <= 0)
            return -3;

        if (out_pos + char_bytes > QR_MAX_CHUNK)
            return -4;

        memcpy(
            qr_page_text + out_pos,
            encoded,
            char_bytes
        );

        out_pos += char_bytes;
    }

    qr_page_text[out_pos] = '\0';

    return out_pos;
}

void my_vm_update_text_funcptr_cb(VMUINT8 *text, VMUINT8 *cursor, VMINT32 text_length)
{
    VMINT result;

    if (resizing_editor || loading_file)
        return;

    if (!text || text_length < 0)
        return;

    /*
     * Synchronize current editor length.
     */
    editor_text_words = text_length;

    /*
     * Recalculate pagination.
     */
    result = qr_update_pages();

    if (result < 0)
        return;

    /*
     * Prepare first QR page.
     */
    result = qr_prepare_page();

    if (result < 0)
    {
        qr_free_cache();
        qr_update_center_label();
        return;
    }

    /*
     * Generate QR.
     */
    qr_generate_current_page();

    if (!history_visible)
        qr_draw_cached_page();

    qr_update_center_label();
}

void func_center_key(void)
{
    if (history_visible)
        return;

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


