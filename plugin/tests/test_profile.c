/*
 * smartLoad - realistic loading for X-Plane 12
 * Copyright (C) 2026 smartLoad contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Profiles: parsing, validation, matching, finding and applying.
 */
#include "test.h"

#include "profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const k_a346 =
    "{\"schema_version\":1,\"id\":\"toliss-a346\",\"name\":\"ToLiss A340\","
    "\"status\":\"tested\",\"adapter\":\"toliss\","
    "\"match\":{\"acf_file\":\"^a340-600.*\\\\.acf$\",\"icao\":[\"A346\"],"
    "\"author\":\"kiwi\"},"
    "\"weights\":{\"mzfw_kg\":245000,\"mtow_kg\":368000,\"mlw_kg\":259000,"
    "\"variants\":[{\"name\":\"HGW\",\"min_sim_mtow_kg\":375000,"
    "\"mzfw_kg\":251000,\"mtow_kg\":380000,\"mlw_kg\":265000}]},"
    "\"cabin\":{\"zones\":[{\"name\":\"Fwd\",\"seats\":220},"
    "{\"id\":\"AFT\",\"seats\":220}]},"
    "\"holds\":[{\"id\":\"FWD\",\"max_kg\":30482,\"door\":\"FWD cargo\","
    "\"station\":3,\"type\":\"uld\"},"
    "{\"id\":\"AFT\",\"name\":\"Aft + bulk\",\"max_kg\":26329}],"
    "\"doors\":[{\"id\":\"L1\",\"type\":\"pax\",\"index\":0,\"default\":true,"
    "\"boarding_rate\":15},{\"id\":\"L2\",\"type\":\"pax\",\"index\":2},"
    "{\"id\":\"FWD cargo\",\"type\":\"cargo\",\"index\":0}],"
    "\"fuel\":{\"rate_kg_min\":1500,\"density_kg_l\":0.79,"
    "\"tanks\":[{\"index\":0,\"name\":\"Center\"},{\"index\":7,"
    "\"name\":\"Trim\"}],\"sequence\":[[1,2,3,4],[0,7]]},"
    "\"toliss\":{\"apply_interval_s\":2,\"ext_pwr_index\":3}}";

static void test_regex(void)
{
    CHECK(sl_regex_match("a319.*\\.acf", "a319_StdDef.acf"));
    CHECK(sl_regex_match("a319.*\\.acf", "A319.ACF"));
    CHECK(!sl_regex_match("a319.*\\.acf", "a320.acf"));
    CHECK(!sl_regex_match("a319\\.acf", "a319xacf"));
    CHECK(sl_regex_match("^a340-600.*\\.acf$", "A340-600_StdDef.acf"));
    CHECK(!sl_regex_match("^a340", "my_a340.acf"));
    CHECK(!sl_regex_match("acf$", "a340.acf.bak"));
    CHECK(sl_regex_match("", "anything"));
    CHECK(sl_regex_match("a.*b.*c", "xaxxbxxcx"));
}

static void test_parse(void)
{
    sl_profile p;
    cJSON *json = cJSON_Parse(k_a346);

    CHECK(sl_profile_parse(&p, json, "a346.json") == 0);
    cJSON_Delete(json);
    CHECK(strcmp(p.id, "toliss-a346") == 0);
    CHECK(strcmp(p.adapter, "toliss") == 0);
    CHECK(strcmp(p.status, "tested") == 0);
    CHECK(p.n_match_icao == 1 && strcmp(p.match_icao[0], "A346") == 0);
    CHECK(p.mzfw_kg == 245000.0 && p.n_variants == 1);
    CHECK(p.n_zones == 2 && p.zones[1].seats == 220);
    CHECK(strcmp(p.zones[1].name, "AFT") == 0);
    CHECK(p.n_holds == 2 && strcmp(p.holds[1].name, "Aft + bulk") == 0);
    CHECK(p.holds[0].door == 3 && p.holds[0].station == 4);
    CHECK(p.holds[1].door == 0 && p.holds[1].station == 0);
    CHECK(p.n_doors == 3 && p.doors[0].default_used);
    CHECK(!p.doors[1].default_used);
    CHECK(p.doors[1].index == 2 && p.doors[2].type == SL_DOOR_CARGO);
    CHECK(p.doors[0].board_rate == 15.0);
    CHECK(p.holds[0].rate_kg_min == 500.0 && p.holds[1].rate_kg_min == 0.0);
    CHECK(p.fuel_density_kg_l == 0.79);
    CHECK(p.fuel_rate_kg_min == 1500.0);
    CHECK(p.apply_interval_s == 2.0 && p.ext_pwr_index == 3);
    /* tanks 0 and 7 named, 1-4 only in the sequence */
    CHECK(p.n_tanks == 6);

    /* Errors are counted; the profile is still filled as far as possible */
    json = cJSON_Parse("{\"id\":\"x\",\"adapter\":\"other\","
                       "\"weights\":{\"pax_weight_kg\":500},"
                       "\"cabin\":{\"zones\":[{\"name\":\"A\"}]},"
                       "\"holds\":{}}");
    /* schema_version, adapter, pax weight, seats, holds type */
    CHECK(sl_profile_parse(&p, json, "bad.json") == 5);
    cJSON_Delete(json);
    CHECK(strcmp(p.id, "x") == 0 && p.pax_weight_kg == 0.0);
}

static void test_match_and_apply(void)
{
    sl_profile p;
    sl_aircraft_info info;
    sl_layout layout;
    cJSON *json = cJSON_Parse(k_a346);

    sl_profile_parse(&p, json, "a346.json");
    cJSON_Delete(json);
    memset(&info, 0, sizeof(info));
    snprintf(info.acf_file, sizeof(info.acf_file), "A340-600.acf");
    snprintf(info.icao, sizeof(info.icao), "A346");
    snprintf(info.author, sizeof(info.author), "GlidingKiwi");
    CHECK(sl_profile_match(&p, &info) == 3);
    snprintf(info.icao, sizeof(info.icao), "A343");
    CHECK(sl_profile_match(&p, &info) == 0);
    p.match_acf[0] = '\0';
    p.n_match_icao = 0;
    p.match_author[0] = '\0';
    CHECK(sl_profile_match(&p, &info) == -1);

    /* The sim reports the HGW MTOW: HGW limits */
    memset(&layout, 0, sizeof(layout));
    layout.mtow_kg = 381018.0;
    layout.n_zones = 1;
    layout.n_tanks = 3;
    layout.tanks[0].index = 0;
    layout.tanks[0].step = 1;
    layout.tanks[1].index = 1;
    layout.tanks[2].index = 7;
    sl_profile_apply(&p, &layout);
    CHECK(layout.mzfw_kg == 251000.0 && layout.mtow_kg == 380000.0);
    CHECK(layout.mlw_kg == 265000.0);
    CHECK(layout.n_zones == 2 && sl_layout_seats(&layout) == 440);
    CHECK(layout.n_holds == 2 && layout.holds[0].max_kg == 30482.0);
    CHECK(strcmp(layout.tanks[0].name, "Center") == 0);
    CHECK(layout.tanks[0].step == 1 && layout.tanks[1].step == 0);
    CHECK(strcmp(layout.tanks[2].name, "Trim") == 0);

    /* Regular variant */
    layout.mtow_kg = 369000.0;
    sl_profile_apply(&p, &layout);
    CHECK(layout.mzfw_kg == 245000.0 && layout.mtow_kg == 368000.0);
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");

    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
}

static const char *const k_files[] = {
    "a_icao.json", "b_both.json", "c_bad.json", "d_other.json", "readme.txt"
};

static void test_find(void)
{
    size_t i;
    char dir[] = "/tmp/sl_profile_XXXXXX";
    char path[1024];
    char acf_dir[600];
    sl_profile p;
    sl_aircraft_info info;

    CHECK(mkdtemp(dir) != NULL);
    memset(&info, 0, sizeof(info));
    snprintf(info.acf_file, sizeof(info.acf_file), "a319.acf");
    snprintf(info.icao, sizeof(info.icao), "A319");
    snprintf(info.author, sizeof(info.author), "Gliding Kiwi");
    snprintf(acf_dir, sizeof(acf_dir), "%s/acf", dir);
    snprintf(info.acf_path, sizeof(info.acf_path), "%s/a319.acf", acf_dir);

    /* icao only (1) < icao + author (2); invalid files are skipped */
    snprintf(path, sizeof(path), "%s/a_icao.json", dir);
    write_text(path, "{\"schema_version\":1,\"id\":\"icao\","
                     "\"match\":{\"icao\":\"A319\"}}");
    snprintf(path, sizeof(path), "%s/b_both.json", dir);
    write_text(path, "{\"schema_version\":1,\"id\":\"both\","
                     "\"match\":{\"icao\":\"A319\",\"author\":\"KIWI\"}}");
    snprintf(path, sizeof(path), "%s/c_bad.json", dir);
    write_text(path, "{\"schema_version\":1,\"id\":\"bad\","
                     "\"match\":{\"icao\":\"A319\",\"author\":\"Kiwi\","
                     "\"acf_file\":\"a319\"},\"holds\":5}");
    snprintf(path, sizeof(path), "%s/d_other.json", dir);
    write_text(path, "{\"schema_version\":1,\"id\":\"other\","
                     "\"match\":{\"icao\":\"B738\"}}");
    snprintf(path, sizeof(path), "%s/readme.txt", dir);
    write_text(path, "not a profile");
    CHECK(sl_profile_find(&p, &info, dir) == 1);
    CHECK(strcmp(p.id, "both") == 0);
    CHECK(sl_profile_find(&p, &info, NULL) == 0);

    /* A user profile wins over a better shipped match */
    snprintf(path, sizeof(path), "%s/user", dir);
    CHECK(mkdir(path, 0700) == 0);
    snprintf(path, sizeof(path), "%s/user/mine.json", dir);
    write_text(path, "{\"schema_version\":1,\"id\":\"mine\","
                     "\"match\":{\"icao\":\"A319\"}}");
    CHECK(sl_profile_find(&p, &info, dir) == 1);
    CHECK(strcmp(p.id, "mine") == 0);
    /* ... but only if it matches */
    write_text(path, "{\"schema_version\":1,\"id\":\"mine\","
                     "\"match\":{\"icao\":\"B738\"}}");
    CHECK(sl_profile_find(&p, &info, dir) == 1);
    CHECK(strcmp(p.id, "both") == 0);
    remove(path);
    snprintf(path, sizeof(path), "%s/user", dir);
    rmdir(path);

    /* The aircraft's own profile wins, without matching */
    CHECK(mkdir(acf_dir, 0700) == 0);
    snprintf(path, sizeof(path), "%s/smartLoad.json", acf_dir);
    write_text(path, "{\"schema_version\":1,\"id\":\"own\"}");
    CHECK(sl_profile_find(&p, &info, dir) == 1);
    CHECK(strcmp(p.id, "own") == 0);

    remove(path);
    rmdir(acf_dir);
    for (i = 0; i < sizeof(k_files) / sizeof(k_files[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, k_files[i]);
        remove(path);
    }
    rmdir(dir);
}

/* The profiles shipped in the repository are valid and match. */
static void test_shipped(void)
{
    sl_profile p;
    sl_aircraft_info info;

    CHECK(sl_profile_load(&p, SL_PROFILES_DIR "/toliss_a319.json") == 0);
    CHECK(sl_profile_load(&p, SL_PROFILES_DIR "/toliss_a346.json") == 0);
    memset(&info, 0, sizeof(info));
    snprintf(info.acf_file, sizeof(info.acf_file), "a319_StdDef.acf");
    snprintf(info.icao, sizeof(info.icao), "A319");
    CHECK(sl_profile_find(&p, &info, SL_PROFILES_DIR) == 1);
    CHECK(strcmp(p.id, "toliss-a319") == 0 && p.mzfw_kg == 58500.0);
    snprintf(info.acf_file, sizeof(info.acf_file), "A340-600.acf");
    snprintf(info.icao, sizeof(info.icao), "A346");
    CHECK(sl_profile_find(&p, &info, SL_PROFILES_DIR) == 1);
    CHECK(strcmp(p.id, "toliss-a346") == 0 && p.n_variants == 1);
}

/* The export keeps doors, hold doors, stations and loader rates. */
static void test_export_roundtrip(void)
{
    char dir[] = "/tmp/sl_export_rt_XXXXXX";
    char path[1024];
    sl_aircraft_info info;
    sl_layout l;
    sl_profile p;

    CHECK(mkdtemp(dir) != NULL);
    memset(&info, 0, sizeof(info));
    snprintf(info.acf_file, sizeof(info.acf_file), "A330.acf");
    snprintf(info.icao, sizeof(info.icao), "A333");
    memset(&l, 0, sizeof(l));
    l.mtow_kg = 242000.0;
    l.n_zones = 2;
    snprintf(l.zones[0].name, SL_NAME_LEN, "Fwd");
    l.zones[0].seats = 100;
    l.zones[0].station = 1;
    snprintf(l.zones[1].name, SL_NAME_LEN, "Aft");
    l.zones[1].seats = 150;
    l.zones[1].station = 3;
    l.n_doors = 2;
    snprintf(l.doors[0].name, SL_NAME_LEN, "L1");
    l.doors[0].default_used = 1;
    l.doors[0].board_rate = 18.0;
    snprintf(l.doors[1].name, SL_NAME_LEN, "FWD cargo");
    l.doors[1].type = SL_DOOR_CARGO;
    l.doors[1].index = 8;
    l.n_holds = 1;
    snprintf(l.holds[0].name, SL_NAME_LEN, "Fwd hold");
    l.holds[0].door = 2;
    l.holds[0].station = 4;
    l.holds[0].rate_kg_min = 500.0;
    CHECK(sl_profile_export(&info, &l, "generic", dir, path, sizeof(path))
          == 0);
    CHECK(sl_profile_load(&p, path) == 0);
    CHECK(p.n_zones == 2 && p.zones[1].station == 3);
    CHECK(p.n_doors == 2 && p.doors[0].default_used);
    CHECK(p.doors[0].board_rate == 18.0 && p.doors[1].index == 8);
    CHECK(p.doors[1].type == SL_DOOR_CARGO);
    CHECK(p.n_holds == 1 && p.holds[0].door == 2);
    CHECK(p.holds[0].station == 4 && p.holds[0].rate_kg_min == 500.0);
    remove(path);
    rmdir(dir);
}

void test_profile(void)
{
    test_export_roundtrip();
    test_shipped();
    test_regex();
    test_parse();
    test_match_and_apply();
    test_find();
}
