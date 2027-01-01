#pragma once
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1

struct httpd_req_t {
    const char* auth_hdr   = nullptr;
    const char* cookie_hdr = nullptr;
    const char* query_str  = nullptr;
};

inline esp_err_t httpd_req_get_hdr_value_str(httpd_req_t* req, const char* field, char* val, size_t val_size) {
    if (!req || !field || !val || val_size == 0) return ESP_FAIL;
    const char* src = nullptr;
    if (strcmp(field, "Authorization") == 0) src = req->auth_hdr;
    else if (strcmp(field, "Cookie") == 0)   src = req->cookie_hdr;
    if (!src) return ESP_FAIL;
    strncpy(val, src, val_size - 1);
    val[val_size - 1] = '\0';
    return ESP_OK;
}

inline esp_err_t httpd_req_get_url_query_str(httpd_req_t* req, char* buf, size_t buf_len) {
    if (!req || !req->query_str || !buf || buf_len == 0) return ESP_FAIL;
    strncpy(buf, req->query_str, buf_len - 1);
    buf[buf_len - 1] = '\0';
    return ESP_OK;
}

inline esp_err_t httpd_query_key_value(const char* qry, const char* key, char* val, size_t val_size) {
    if (!qry || !key || !val) return ESP_FAIL;
    char pat[32];
    snprintf(pat, sizeof(pat), "%s=", key);
    const char* p = strstr(qry, pat);
    if (!p) return ESP_FAIL;
    p += strlen(pat);
    size_t i = 0;
    while (p[i] && p[i] != '&' && i + 1 < val_size) {
        val[i] = p[i];
        ++i;
    }
    val[i] = '\0';
    return ESP_OK;
}
