// 通用文件上传模块，不解析具体业务的 JSON。
#include "http_client.h"
#include <curl/curl.h>
#include <glib.h>
#include <stdio.h>

/**
 * @brief 统一检查 libcurl 返回码，失败时打印出错步骤和具体原因。
 * @param result 本次 libcurl 调用返回的 CURLcode
 * @param operation 当前操作的名称，用于定位失败步骤
 * @return 成功返回 0，失败返回 -1，由调用者负责清理本次请求的资源。
 */
static int check_curl_error(CURLcode result, const char *operation)
{
    if (result == CURLE_OK)
        return 0;

    fprintf(stderr, "%s失败：%s\n", operation, curl_easy_strerror(result));
    return -1;
}

/**
 * @brief libcurl 可能分多次交付响应，每次追加到已有内容后面。
 * @param data 当前数据块，不保证以 '\0' 结尾
 * @param size 每个元素的字节数
 * @param count 元素数量
 * @param context 接收响应的 GString
 * @return 已接收字节数，超过 16 MiB 则返回 0 中止接收。
 */
static size_t append_response(char *data, size_t size, size_t count, void *context)
{
    // ① 取回 CURLOPT_WRITEDATA 传入的缓冲区。body->len 是之前累计收到的字节数。
    GString *body = context;

    // ② 先用剩余容量做除法，避免直接计算 size * count 时发生整数溢出。
    const size_t limit = 16 * 1024 * 1024;
    if (size && count > (limit - body->len) / size)
        return 0;

    // ③ 按实际长度追加，保留之前的响应。返回值告诉 libcurl 本次处理了多少字节。
    size_t bytes = size * count;
    g_string_append_len(body, data, (gssize)bytes);
    return bytes;
}

/**
 * @brief 两种上传方式共用一个请求流程，只有准备文件内容时需要区分来源。
 * @param url   服务端接口地址，例如 http://127.0.0.1:8000/analyze
 * @param field 服务端约定的表单字段名，当前 FastAPI 接口要求填写 "file"。
 * @param path  本地文件路径，传 NULL 表示使用内存中的 JPEG。
 * @param data  内存中的 JPEG 地址，上传本地文件时传 NULL。
 * @param size  JPEG 实际字节数，上传本地文件时传 0。
 * @return 传输成功且 HTTP 状态为 2xx 时返回响应字符串，用完由调用者 g_free()。
 *         参数为空、配置失败、传输失败或 HTTP 状态异常时返回 NULL。
 * @note 调用前先初始化 libcurl。此函数会阻塞当前线程，整个请求最多等待 120 秒。
 */
static char *post_form(const char *url, const char *field, const char *path,
                       const unsigned char *data, size_t size)
{
    // ① 两个入口已分别检查图片来源，这里检查公共参数。
    if (!url || !*url || !field || !*field)
        return NULL;

    CURL *curl = curl_easy_init();
    if (!curl)
        return NULL;

    // ② 分开准备接收和发送的数据。body 保存响应，form 是上传表单，part 是文件项。
    GString *body = g_string_new(NULL);
    curl_mime *form = curl_mime_init(curl);
    curl_mimepart *part = form ? curl_mime_addpart(form) : NULL;
    long status = 0;
    int success = 0;

    if (!part) {
        fprintf(stderr, "创建上传表单或文件项失败\n");
        goto cleanup;
    }

    CURLcode rc;
    // ③ 两种方式使用相同的表单字段名，服务端都按文件接收。
    rc = curl_mime_name(part, field);
    if (check_curl_error(rc, "设置文件字段名") < 0)
        goto cleanup;

    if (path) {
        // 文件上传时，libcurl 在执行请求时从路径读取内容。
        rc = curl_mime_filedata(part, path);
        if (check_curl_error(rc, "指定上传文件") < 0)
            goto cleanup;
    } else {
        // JPEG 中间可能有 0 字节，必须按 size 复制，不能用 strlen()。
        rc = curl_mime_data(part, (const char *)data, size);
        if (check_curl_error(rc, "复制图片到表单") < 0)
            goto cleanup;

        // 文件名让 FastAPI 把这一项识别为上传文件。磁盘上不会创建 leaf.jpg。
        rc = curl_mime_filename(part, "leaf.jpg");
        if (check_curl_error(rc, "设置表单文件名") < 0)
            goto cleanup;

        rc = curl_mime_type(part, "image/jpeg");
        if (check_curl_error(rc, "设置图片类型") < 0)
            goto cleanup;
    }

    // ④ 设置请求地址，使用 multipart/form-data 上传表单。
    rc = curl_easy_setopt(curl, CURLOPT_URL, url);
    if (check_curl_error(rc, "设置请求地址") < 0)
        goto cleanup;

    rc = curl_easy_setopt(curl, CURLOPT_MIMEPOST, form);
    if (check_curl_error(rc, "设置上传表单") < 0)
        goto cleanup;

    // ⑤ 每收到一块响应，libcurl 都调用 append_response，并将 body 作为第 4 个参数。
    rc = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, append_response);
    if (check_curl_error(rc, "注册接收回调") < 0)
        goto cleanup;

    rc = curl_easy_setopt(curl, CURLOPT_WRITEDATA, body);
    if (check_curl_error(rc, "设置响应缓冲区") < 0)
        goto cleanup;

    // ⑥ 连接限时 5 秒，整个请求限时 120 秒（含连接和等待推理）。本机地址直连。
    rc = curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    if (check_curl_error(rc, "设置连接超时") < 0)
        goto cleanup;

    rc = curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);
    if (check_curl_error(rc, "设置请求总超时") < 0)
        goto cleanup;

    rc = curl_easy_setopt(curl, CURLOPT_NOPROXY, "127.0.0.1,localhost");
    if (check_curl_error(rc, "设置本机直连") < 0)
        goto cleanup;

    // ⑦ 执行请求，等待文件上传和响应接收完成。
    rc = curl_easy_perform(curl);
    if (check_curl_error(rc, "上传文件并接收响应") < 0)
        goto cleanup;

    // ⑧ 传输完成也可能收到 404 或 500，因此还要检查服务端返回的 HTTP 状态码。
    rc = curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (check_curl_error(rc, "读取 HTTP 状态码") < 0)
        goto cleanup;

    if (status < 200 || status >= 300) {
        fprintf(stderr, "HTTP 状态 %ld，响应 %.256s\n", status, body->str);
        goto cleanup;
    }
    success = 1;

cleanup:
    // ⑨ 成功和失败都释放请求句柄和表单。表单会一并释放所属的文件项 part。
    curl_easy_cleanup(curl);
    curl_mime_free(form);

    // 成功时 !success 为 0，保留字符串交给调用者。失败时连同字符串一起释放，返回 NULL。
    return g_string_free(body, !success);
}

/**
 * @brief 从磁盘上传文件，保留原来的路径调用方式。
 * @param url 请求地址
 * @param field 表单字段名
 * @param path 文件路径
 * @return 成功返回需用 g_free() 释放的响应正文，失败返回 NULL。
 */
char *http_post_file(const char *url, const char *field, const char *path)
{
    if (!path || !*path)
        return NULL;

    return post_form(url, field, path, NULL, 0);
}

/**
 * @brief 直接上传 JPEG 数据，调用者无需先将图片写入文件。
 * @param url 请求地址
 * @param field 表单字段名
 * @param data 调用者持有的图片地址
 * @param size 图片的实际字节数
 * @return 成功返回需用 g_free() 释放的响应正文，失败返回 NULL。
 */
char *http_post_buffer(const char *url, const char *field,
                       const unsigned char *data, size_t size)
{
    if (!data || !size)
        return NULL;

    return post_form(url, field, NULL, data, size);
}
