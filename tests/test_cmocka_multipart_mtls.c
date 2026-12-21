/**
  * Copyright 2026 Comcast Cable Communications Management, LLC
  *
  * Licensed under the Apache License, Version 2.0 (the "License");
  * you may not use this file except in compliance with the License.
  * You may obtain a copy of the License at
  *
  *     http://www.apache.org/licenses/LICENSE-2.0
  *
  * Unless required by applicable law or agreed to in writing, software
  * distributed under the License is distributed on an "AS IS" BASIS,
  * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
  * See the License for the specific language governing permissions and
  * limitations under the License.
  *
 */

/* Tests of webcfg_http_request() with the cert selector (mTLS) enabled and the selector mocked. */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <setjmp.h>
#include <cmocka.h>
#include <curl/curl.h>

#include "../src/webcfg_log.h"
#include "../src/webcfg_param.h"
#include "../src/webcfg.h"
#include "../src/webcfg_multipart.h"
#include "../src/webcfg_helpers.h"
#include "../src/webcfg_db.h"
#include "../src/webcfg_notify.h"
#include "../src/webcfg_metadata.h"
#include "../src/webcfg_generic.h"
#include "../src/webcfg_event.h"
#include "../src/webcfg_auth.h"
#include "../src/webcfg_blob.h"
#include "../src/webcfg_timer.h"
#include "rdkcertselector.h"

#define UNUSED(x) (void )(x)

#undef curl_easy_setopt
#undef curl_easy_getinfo

/*----------------------------------------------------------------------------*/
/*                                  curl mock                                 */
/*----------------------------------------------------------------------------*/
#define MAX_QUEUED_RESULTS 16

static int g_performCalls = 0;
static CURLcode g_performResults[MAX_QUEUED_RESULTS];
static int g_performResultCount = 0;
static long g_httpCode = 0;

int Get_Webconfig_URL(char *pString)
{
    strcpy(pString, "http://example.com/config.xml");
    return 0;
}

int Get_Supplementary_URL(char *name, char *pString)
{
    UNUSED(name);
    strcpy(pString, "http://example.com/config.xml");
    return 0;
}

CURL *curl_easy_init(void)
{
    return (CURL *) &g_performCalls;
}

/* returns the queued results in order, CURLE_OK once the queue is used up */
CURLcode curl_easy_perform(CURL *curl)
{
    CURLcode rc = CURLE_OK;

    UNUSED(curl);
    if(g_performCalls < g_performResultCount)
    {
        rc = g_performResults[g_performCalls];
    }
    g_performCalls++;
    return rc;
}

CURLcode curl_easy_setopt(CURL *easy, CURLoption option, ...)
{
    UNUSED(easy);
    UNUSED(option);
    return CURLE_OK;
}

CURLcode curl_easy_getinfo(CURL *easy, CURLINFO info, ...)
{
    va_list args;

    UNUSED(easy);
    va_start(args, info);
    if(info == CURLINFO_RESPONSE_CODE)
    {
        long *code = va_arg(args, long *);
        *code = g_httpCode;
    }
    else if(info == CURLINFO_TOTAL_TIME)
    {
        double *total = va_arg(args, double *);
        *total = 0.1;
    }
    va_end(args);
    return CURLE_OK;
}

void curl_easy_cleanup(CURL *easy)
{
    UNUSED(easy);
}

/*----------------------------------------------------------------------------*/
/*                             cert selector mock                             */
/*----------------------------------------------------------------------------*/
/* BEGIN CERT SELECTOR MOCK */
static int g_certCount = 3;          /* certs the selector can offer */
static int g_selInitFails = 0;       /* rdkcertselector_new() returns NULL */
static int g_selIdx = 0;             /* index of the cert offered next */
static int g_selWaitingStatus = 0;   /* getCert() done, setCurlStatus() not called yet */
static int g_newCalls = 0;
static int g_freeCalls = 0;
static int g_getCalls = 0;
static int g_setCalls = 0;
static char g_selUri[32];
static char g_selPass[8];

struct rdkcertselector_s
{
    int unused;
};

/* curl codes the real selector treats as a certificate/TLS problem */
static int is_cert_error(unsigned int curlStat)
{
    switch(curlStat)
    {
        case 35: case 51: case 53: case 54: case 58: case 59: case 60: case 64:
        case 66: case 77: case 80: case 82: case 83: case 90: case 91:
            return 1;
        default:
            return 0;
    }
}

rdkcertselector_h rdkcertselector_new(const char *certsel_path, const char *hrotprop_path, const char *cert_group)
{
    UNUSED(certsel_path);
    UNUSED(hrotprop_path);
    UNUSED(cert_group);
    g_newCalls++;
    if(g_selInitFails)
    {
        return NULL;
    }
    g_selIdx = 0;
    g_selWaitingStatus = 0;
    return (rdkcertselector_h) calloc(1, sizeof(struct rdkcertselector_s));
}

void rdkcertselector_free(rdkcertselector_h *thiscertsel)
{
    g_freeCalls++;
    if(thiscertsel != NULL && *thiscertsel != NULL)
    {
        free(*thiscertsel);
        *thiscertsel = NULL;
    }
}

char *rdkcertselector_getEngine(rdkcertselector_h thiscertsel)
{
    UNUSED(thiscertsel);
    return NULL;
}

rdkcertselectorStatus_t rdkcertselector_getCert(rdkcertselector_h thiscertsel, char **cert_uri, char **cert_pass)
{
    UNUSED(thiscertsel);
    g_getCalls++;
    /* like the real selector, getCert() fails until the result of the previous one is reported */
    if(g_selWaitingStatus)
    {
        return certselectorGeneralFailure;
    }
    if(g_selIdx >= g_certCount)
    {
        return certselectorFileNotFound;
    }
    snprintf(g_selUri, sizeof(g_selUri), "file:///mock/cert%d", g_selIdx);
    snprintf(g_selPass, sizeof(g_selPass), "pw");
    *cert_uri = g_selUri;
    *cert_pass = g_selPass;
    g_selWaitingStatus = 1;
    return certselectorOk;
}

rdkcertselectorRetry_t rdkcertselector_setCurlStatus(rdkcertselector_h thiscertsel, unsigned int curlStat, const char *logEndpoint)
{
    UNUSED(thiscertsel);
    UNUSED(logEndpoint);
    g_setCalls++;
    if(!g_selWaitingStatus)
    {
        return RETRY_ERROR;
    }
    g_selWaitingStatus = 0;
    memset(g_selPass, 0, sizeof(g_selPass));
    if(curlStat == 0)
    {
        g_selIdx = 0;
        return NO_RETRY;
    }
    if(is_cert_error(curlStat) && (g_selIdx + 1) < g_certCount)
    {
        g_selIdx++;
        return TRY_ANOTHER;
    }
    g_selIdx = 0;
    return NO_RETRY;
}
/* END CERT SELECTOR MOCK */

/*----------------------------------------------------------------------------*/
/*                                   helpers                                  */
/*----------------------------------------------------------------------------*/
static void reset_mocks(void)
{
    g_certCount = 3;
    g_selInitFails = 0;
    g_selIdx = 0;
    g_selWaitingStatus = 0;
    g_newCalls = 0;
    g_freeCalls = 0;
    g_getCalls = 0;
    g_setCalls = 0;
    g_performCalls = 0;
    g_performResultCount = 0;
    g_httpCode = 304;
}

static void queue_result(CURLcode rc)
{
    assert_true(g_performResultCount < MAX_QUEUED_RESULTS);
    g_performResults[g_performResultCount++] = rc;
}

/* one sync request, the result of the request is reported through code */
static WEBCFG_STATUS do_sync(long *code)
{
    char *config = NULL;
    char *transaction_id = NULL;
    char contentType[64] = {0};
    size_t dataSize = 0;
    char docname[64] = {0};
    WEBCFG_STATUS ret;

    set_global_supplementarySync(0);
    ret = webcfg_http_request(&config, 0, 0, code, &transaction_id, contentType, &dataSize, docname);
    free(transaction_id);
    free(config);
    return ret;
}

/* start every test without a cert selector instance, a request with no cert makes webcfg release it */
static int test_setup(void **state)
{
    long code = 0;

    UNUSED(state);
    reset_mocks();
    g_certCount = 0;
    do_sync(&code);
    reset_mocks();
    return 0;
}

/*----------------------------------------------------------------------------*/
/*                                    tests                                   */
/*----------------------------------------------------------------------------*/
/* the cert selector can not be created: no connection is made, the next request tries again */
static void test_mtls_selector_init_fails(void **state)
{
    long code = -1;

    UNUSED(state);
    g_selInitFails = 1;
    g_httpCode = 0;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 0);
    assert_int_equal(g_performCalls, 0);
    assert_int_equal(g_getCalls, 0);

    g_selInitFails = 0;
    g_httpCode = 304;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_performCalls, 1);
    assert_int_equal(g_setCalls, 1);
}

/* no certificate is available: no connection is made, the selector is released and used again later */
static void test_mtls_no_cert_available(void **state)
{
    long code = -1;

    UNUSED(state);
    g_certCount = 0;
    g_httpCode = 0;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 0);
    assert_int_equal(g_getCalls, 1);
    assert_int_equal(g_performCalls, 0);
    assert_int_equal(g_setCalls, 0);
    assert_int_equal(g_freeCalls, 1);

    /* a cert shows up, the next request connects */
    g_certCount = 2;
    g_httpCode = 304;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_newCalls, 2);
    assert_int_equal(g_performCalls, 1);
    assert_int_equal(g_setCalls, 1);
}

/* certificate errors move on to the next certificates in the same request */
static void test_mtls_cert_fallback(void **state)
{
    long code = -1;

    UNUSED(state);
    g_certCount = 3;
    queue_result((CURLcode) 58);
    queue_result((CURLcode) 35);
    queue_result(CURLE_OK);
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_getCalls, 3);
    assert_int_equal(g_performCalls, 3);
    assert_int_equal(g_setCalls, 3);
    assert_int_equal(g_freeCalls, 0);
}

/* a failure that is not a certificate problem is not retried with another cert, the next request connects */
static void test_mtls_non_cert_failure(void **state)
{
    long code = -1;

    UNUSED(state);
    g_certCount = 3;
    g_httpCode = 0;
    queue_result(CURLE_COULDNT_RESOLVE_HOST);
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 0);
    assert_int_equal(g_getCalls, 1);
    assert_int_equal(g_performCalls, 1);
    assert_int_equal(g_setCalls, 1);

    g_httpCode = 304;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_getCalls, 2);
    assert_int_equal(g_performCalls, 2);
    assert_int_equal(g_setCalls, 2);
}

/* every cert fails: the result of every attempt is reported, the next sync still connects */
static void test_mtls_retry_exhausted_then_next_sync(void **state)
{
    long code = -1;
    int i;

    UNUSED(state);
    g_certCount = LIST_MAX;
    g_httpCode = 0;
    for(i = 0; i < LIST_MAX; i++)
    {
        queue_result((CURLcode) 58);
    }
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 0);
    assert_int_equal(g_getCalls, LIST_MAX);
    assert_int_equal(g_performCalls, LIST_MAX);
    assert_int_equal(g_setCalls, LIST_MAX);

    g_httpCode = 304;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_getCalls, LIST_MAX + 1);
    assert_int_equal(g_performCalls, LIST_MAX + 1);
    assert_int_equal(g_setCalls, LIST_MAX + 1);
}

/* the last allowed attempt succeeds: its result is reported too, the next sync still connects */
static void test_mtls_last_attempt_succeeds(void **state)
{
    long code = -1;
    int i;

    UNUSED(state);
    g_certCount = LIST_MAX;
    for(i = 0; i < (LIST_MAX - 1); i++)
    {
        queue_result((CURLcode) 58);
    }
    queue_result(CURLE_OK);
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_performCalls, LIST_MAX);
    assert_int_equal(g_setCalls, LIST_MAX);

    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_getCalls, LIST_MAX + 1);
    assert_int_equal(g_performCalls, LIST_MAX + 1);
    assert_int_equal(g_setCalls, LIST_MAX + 1);
}

/* the selector keeps offering certs: the request stops at the attempt limit, the selector is still usable */
static void test_mtls_attempt_limit_reached(void **state)
{
    long code = -1;
    int i;

    UNUSED(state);
    g_certCount = LIST_MAX + 2;
    g_httpCode = 0;
    for(i = 0; i < LIST_MAX; i++)
    {
        queue_result((CURLcode) 58);
    }
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 0);
    assert_int_equal(g_performCalls, LIST_MAX);
    assert_int_equal(g_setCalls, LIST_MAX);

    g_httpCode = 304;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_performCalls, LIST_MAX + 1);
    assert_int_equal(g_setCalls, LIST_MAX + 1);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_setup(test_mtls_selector_init_fails, test_setup),
        cmocka_unit_test_setup(test_mtls_no_cert_available, test_setup),
        cmocka_unit_test_setup(test_mtls_cert_fallback, test_setup),
        cmocka_unit_test_setup(test_mtls_non_cert_failure, test_setup),
        cmocka_unit_test_setup(test_mtls_retry_exhausted_then_next_sync, test_setup),
        cmocka_unit_test_setup(test_mtls_last_attempt_succeeds, test_setup),
        cmocka_unit_test_setup(test_mtls_attempt_limit_reached, test_setup)
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
