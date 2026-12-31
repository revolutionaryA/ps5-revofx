// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include "../../m3b3/revo_stab.h"
#include "../../m3b3/revo/display.h"
#include "../../m3b3/revo/store.h"

static unsigned checks;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr,"line %d: %s\n",__LINE__,#x); std::exit(1); } } while (0)
static bool clean(const char *text) {
    return text && *text && !std::strpbrk(text, "\"\\\r\n\t");
}
static void catalog() {
    CHECK(!rv_locale(nullptr) && !rv_locale("C") && !rv_locale("english") && !rv_locale("ja_JP"));
    CHECK(rv_locale("en_US.UTF-8") == RV_EN && rv_locale("EN-GB") == RV_EN);
    CHECK(rv_locale("zh-Hans") == RV_ZH);
    const rv_values factory = rv_defaults();
    CHECK(rv_valid(&factory));
    CHECK(!rv_english(RV_FOLLOW, 0) && rv_english(RV_FOLLOW, RV_EN));
    CHECK(!rv_english(RV_ZH, RV_EN) && rv_english(RV_EN, RV_ZH));
    for (unsigned lang = 0; lang <= 1; ++lang) {
        revo_stab_state tab = {};
        int picks[REVO_STAB_NROWS] = {};
        for (int i = 0; i < RS_RESET; ++i) picks[i] = factory.v[i];
        revo_stab_build(tab, nullptr, picks, lang != 0);
        CHECK(tab.L.n < REVO_STAB_LAB_MAX);
        for (unsigned i = 0; i < tab.L.n; ++i) CHECK(clean(tab.L.s[i]));
        for (int i = 0; i < REVO_STAB_NROWS; ++i) {
            const rv_definition &d = rv_defs[i];
            auto &row = tab.row[i];
            CHECK(clean(d.key) && rv_key(d.key) == i);
            CHECK(row.attr.max - row.attr.min + 1 == d.count);
            CHECK(row.value == row.min_hash + d.initial);
            for (int j = 0; j < d.count; ++j) {
                const unsigned idx = row.min_hash + j - REVO_STAB_LABELS;
                CHECK(idx < tab.L.n && !strcmp(tab.L.s[idx], d.values[lang][j]));
                row.value = row.min_hash + j;
                const int previous = picks[i];
                CHECK(revo_stab_sync_step(tab, picks) == (previous == j ? 0u : 1u << i));
                CHECK(picks[i] == j);
            }
            row.value = UINT32_MAX;
            CHECK(!revo_stab_sync_step(tab,picks) && row.value == row.min_hash + (unsigned)picks[i]);
            picks[i] = d.initial;
            CHECK(revo_stab_sync_step(tab, picks) == 0 && row.value == row.min_hash + d.initial);
        }
    }
    CHECK(revo_stab_page_fits(54,1,17,3,2));
    CHECK(!revo_stab_page_fits(54,2,17,3,2));
    CHECK(!revo_stab_row_fits(32,UINT32_MAX,2));
}
static void timing() {
    rv_apply_state a = {};
    auto v = rv_defaults();
    rv_begin(&a, v);
    v.v[RS_UPSCALER] = RV_SOLIZ;
    v.v[RS_BLUR] = 0;
    v.v[RS_RCAS] = 2;
    CHECK(rv_step(&a, v, 23) == (1u << RS_RCAS));
    CHECK(a.live.v[RS_BLUR] && a.live.v[RS_UPSCALER] == RV_AUTO);
    v.v[RS_UPSCALER] = RV_TAA;
    CHECK(!rv_step(&a, v, 520));
    CHECK(!rv_step(&a, v, 1019));
    CHECK(rv_step(&a, v, 1020) == (1u << RS_UPSCALER));
    CHECK(a.live.v[RS_UPSCALER] == RV_TAA && !rv_step(&a, v, 2000));
    v.v[RS_OVERLAY] = 3;
    CHECK(!rv_step(&a, v, 3000));
    rv_begin(&a, v);
    CHECK(a.live.v[RS_OVERLAY] == 3 && !a.live.v[RS_BLUR]);
    v.v[RS_OVERLAY] = 1;
    CHECK(!rv_step(&a, v, 4000));
}
static void displays() {
    auto v = rv_defaults();
    CHECK(rv_signal(3840,2176) == 0 && rv_signal(1920,1080) == 0);
    CHECK(rv_signal(3840,2160) == 2160 && rv_signal(2560,1440) == 1440);
    CHECK(!rv_resolve({}, v).output);
    rv_display d = {2160,2160,0,1,1,1};
    auto p = rv_resolve(d,v);
    CHECK(p.output == 2160 && p.render == 1260 && p.high_refresh && !p.conflict);
    d.supports_4k120 = 0;
    p = rv_resolve(d,v);
    CHECK(p.output == 2160 && p.render == 1260 && !p.high_refresh && p.conflict);
    v.v[RS_PREFER_HZ] = 1;
    p = rv_resolve(d,v);
    CHECK(p.output == 1440 && p.render == 1440 && p.trim_pool && p.high_refresh);
    v.v[RS_REVOHZ] = 1;
    CHECK(rv_resolve(d,v).output == 2160 && !rv_resolve(d,v).high_refresh);
    v = rv_defaults();
    d.limited_1440 = 1;
    CHECK(rv_resolve(d,v).trim_pool);
    d.limited_1440 = 0;
    d.panel = 1440;
    CHECK(rv_resolve(d,v).trim_pool);
    d.panel = 2160;
    d.signal = 1440;
    CHECK(rv_resolve(d,v).trim_pool);
    CHECK(rv_video_plan(2160,0,1,1,0,v).output == 0);
    CHECK(rv_video_plan(2160,2160,1,0,59.94,v).output == 2160);
    CHECK(rv_video_plan(2160,2160,1,0,119.88,v).high_refresh);
    v.v[RS_PREFER_HZ] = 1;
    CHECK(rv_video_plan(2160,2160,1,0,60,v).output == 2160);
    CHECK(rv_video_plan(2160,1440,1,1,120,v).trim_pool);
    CHECK(rv_intervals_30(60.8) == 2 && rv_intervals_30(119.88) == 4);
    CHECK(!rv_intervals_30(90.0) && !rv_intervals_30(0.0));
}
static void storage(const char *dir) {
    rv_record r = rv_initial(), readback = {};
    CHECK(rv_read(dir, RV_CONFIG, &readback) == 0);
    CHECK(rv_publish(dir, RV_CONFIG, r));
    CHECK(rv_read(dir, RV_CONFIG, &readback) == 1);
    auto request = r;
    request.fields = 1u << RS_ANTILAG;
    request.values.v[RS_ANTILAG] = 1;
    request.ack = 1;
    CHECK(rv_publish(dir, RV_REQUEST, request));
    auto web = r.values;
    web.v[RS_RCAS] = 3;
    CHECK(rv_commit(dir,&r,web,1u << RS_RCAS,r.ack));
    CHECK(rv_service(dir,&r) == 1 && r.revision == 2 && r.ack == 1);
    CHECK(r.values.v[RS_RCAS] == 3 && r.values.v[RS_ANTILAG] == 1);
    CHECK(rv_publish(dir, RV_REQUEST, request) && rv_service(dir,&r) == 0 && r.revision == 2);
    CHECK(rv_read(dir,RV_CONFIG,&readback) == 1 && readback.revision == 2);
    CHECK(!rv_commit("", &r, rv_defaults(), 0, 0));
    char missing[256], path[256];
    CHECK(rv_path(missing,dir,"absent"));
    CHECK(!rv_commit(missing,&r,rv_defaults(),RV_FIELDS,r.ack) && r.revision == 2);
    web.v[RS_RCAS] = 4;
    CHECK(!rv_commit(dir,&r,web,RV_FIELDS,r.ack));
    CHECK(rv_path(path,dir,RV_CONFIG));
    FILE *f = fopen(path,"ab");
    CHECK(f && fputc(0,f) == 0 && fclose(f) == 0);
    CHECK(rv_read(dir,RV_CONFIG,&readback) < 0 && readback.revision == 2);
    CHECK(rv_commit(dir,&r,rv_defaults(),RV_FIELDS,r.ack));
    CHECK(rv_read(dir,RV_CONFIG,&readback) == 1 && !readback.values.v[RS_RCAS]);
    CHECK(unlink(path) == 0);
    if (rv_path(path,dir,RV_REQUEST)) (void)unlink(path);
}
int main(int argc,char **argv) {
    CHECK(argc == 2);
    catalog();
    timing();
    displays();
    storage(argv[1]);
    printf("revo31_test: PASS (%u checks)\n",checks);
}
