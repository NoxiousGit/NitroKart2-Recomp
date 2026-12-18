/* OptionsMenuScreen uses an ARM32 stack and the original toggle row builder.
 * Page three uses the Minimap switch art with independent control IDs. */
enum {
    GRAPHICS_PAGE = 2,
    GRAPHICS_WIDE_SWITCH = 24,
    GRAPHICS_RATE_SWITCH = 26,
    GRAPHICS_APPLY_NOTE = 27,
    GRAPHICS_LABEL_BYTES = 64,
};
enum { OPTIONS_WIDE_ROW=1, OPTIONS_RATE_ROW, OPTIONS_NOTE_ROW };

static _Thread_local Context *graphics_context;

void nk2_options_begin(uint32_t sp, uint32_t *r0, uint32_t *r1, uint32_t *r2, uint32_t *r3) {
    Context *c=graphics_context;
    if (!c || c->options.row) return;
    const uint8_t *page=span(c,sp+0xe4,4,false);
    uint8_t *args=span(c,sp,sizeof c->options.stack,false);
    if (!page || !args || nk2_read_le32(page)!=GRAPHICS_PAGE) return;
    c->options.screen=*r0;
    c->options.args[0]=*r0;
    c->options.args[1]=*r1;
    c->options.args[2]=*r2;
    for (unsigned i=0;i<10;++i) c->options.stack[i]=nk2_read_le32(args+i*4);
    c->options.row=OPTIONS_WIDE_ROW;
    *r3=GRAPHICS_WIDE_SWITCH-1;
    nk3_put_word(args,GRAPHICS_WIDE_SWITCH);
    nk3_put_word(args+0x10,14);
    nk3_put_word(args+0x20,nk2_graphics_settings(c->display)&1u);
}

static bool options_restore_row(Context *c, uint32_t sp, uint32_t *r0, uint32_t *r1,
                                uint32_t *r2, uint8_t **arguments) {
    uint8_t *args=span(c,sp,sizeof c->options.stack,false);
    if (!args) return false;
    *r0=c->options.args[0];
    *r1=c->options.args[1];
    *r2=c->options.args[2];
    for (unsigned i=0;i<10;++i) nk3_put_word(args+i*4,c->options.stack[i]);
    *arguments=args;
    return true;
}

unsigned nk2_options_next(uint32_t sp, uint32_t *r0, uint32_t *r1, uint32_t *r2, uint32_t *r3) {
    Context *c=graphics_context;
    if (!c || c->options.row!=OPTIONS_WIDE_ROW) return 0;
    uint8_t *args;
    if (!options_restore_row(c,sp,r0,r1,r2,&args)) {
        c->options.row=0;
        return 0;
    }
    c->options.row=OPTIONS_RATE_ROW;
    *r3=GRAPHICS_RATE_SWITCH-1;
    nk3_put_word(args,GRAPHICS_RATE_SWITCH);
    nk3_put_word(args+8,c->options.stack[2]+c->options.stack[3]);
    nk3_put_word(args+0x10,14);
    nk3_put_word(args+0x20,(nk2_graphics_settings(c->display)>>1)&1u);
    return 1;
}

unsigned nk2_options_end(uint32_t sp, uint32_t *r0, uint32_t *r1, uint32_t *r2, uint32_t *r3) {
    Context *c=graphics_context;
    if (!c || c->options.row<OPTIONS_RATE_ROW) return 0;
    uint8_t *args;
    if (c->options.row==OPTIONS_RATE_ROW && c->options.from_pause &&
        options_restore_row(c,sp,r0,r1,r2,&args)) {
        // The pause note sits below the first title, above its separator.
        c->options.row=OPTIONS_NOTE_ROW;
        *r3=GRAPHICS_APPLY_NOTE;
        nk3_put_word(args+8,c->options.stack[2]+22);
        return 2;
    }
    c->options.row=0;
    return 1;
}

unsigned nk2_options_label_only(void) {
    return graphics_context && graphics_context->options.row==OPTIONS_NOTE_ROW;
}

int32_t nk2_options_button_x(int32_t x, uint32_t sp) {
    Context *c=graphics_context;
    if (!c || !c->options.row) return x;
    const uint8_t *width=span(c,sp+0x40,4,false);
    return width ? x+20+(110-(int32_t)nk2_read_le32(width))/2 : x;
}

void nk2_options_label(uint32_t *text) {
    Context *c=graphics_context;
    if (!c || !c->options.row || !c->options.scratch) return;
    static const char *const wide_labels[][2]={
        {"Widescreen","(applies on return to menu)"},
        {"Écran large","(retour menu pour appliquer)"},
        {"Schermo ampio","(si applica tornando al menu)"},
        {"Breitbild","(wirksam nach Rückkehr ins Menü)"},
        {"Pantalla ancha","(se aplica al volver al menú)"},
    };
    unsigned language=nk2_graphics_language(c->display);
    const char *label=c->options.row==OPTIONS_RATE_ROW ? "120 FPS" :
        wide_labels[(language<5)?language:0][c->options.row==OPTIONS_NOTE_ROW];
    uint8_t *target=span(c,c->options.scratch,GRAPHICS_LABEL_BYTES,false);
    if (!target) return;
    memcpy(target,label,strlen(label)+1);
    *text=c->options.scratch;
}

void nk2_options_action(uint32_t menu, uint32_t type, uint32_t control) {
    Context *c=graphics_context;
    if (!c || type || menu+0x14!=c->options.screen) return;
    const uint8_t *page=span(c,menu+0x14+0x9c,4,false);
    const uint8_t *id=span(c,control+0x20,4,false);
    if (!page || !id || nk2_read_le32(page)!=GRAPHICS_PAGE) return;
    unsigned widget=nk2_read_le32(id);
    if (widget==GRAPHICS_WIDE_SWITCH || widget==GRAPHICS_RATE_SWITCH)
        nk2_change_graphics_setting(c->display,widget==GRAPHICS_RATE_SWITCH,c->options.from_pause);
}
