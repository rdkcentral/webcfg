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

/* used by the source under test (FOREVER() in webcfg.h) */
int numLoops;

#undef curl_easy_setopt
#undef curl_easy_getinfo

/*----------------------------------------------------------------------------*/
/*                                  curl mock                                 */
/*----------------------------------------------------------------------------*/
#define MAX_QUEUED_RESULTS 16
#define OPT_LEN 64

#if LIBCURL_VERSION_NUM >= 0x075500
#define OPT_PROTOCOLS CURLOPT_PROTOCOLS_STR
#define OPT_REDIR_PROTOCOLS CURLOPT_REDIR_PROTOCOLS_STR
#else
#define OPT_PROTOCOLS CURLOPT_PROTOCOLS
#define OPT_REDIR_PROTOCOLS CURLOPT_REDIR_PROTOCOLS
#endif

/* the client cert and protocol options of a curl handle */
typedef struct
{
    char cert[OPT_LEN];
    char certType[OPT_LEN];
    char pass[OPT_LEN];
    char engine[OPT_LEN];
    long engineDefault;
    char protocols[OPT_LEN];
    char redirProtocols[OPT_LEN];
} curl_opts_t;

static curl_opts_t g_opts;                          /* options of the current handle */
static curl_opts_t g_perform[MAX_QUEUED_RESULTS];   /* options of the handle at every curl_easy_perform() */
static int g_performCalls = 0;
static CURLcode g_performResults[MAX_QUEUED_RESULTS];
static int g_performResultCount = 0;
static long g_httpCode = 0;
static int g_failOption = -1;                       /* curl option that can not be set, -1 for none */
static int g_failOptionSkip = 0;                    /* successful sets of that option before it starts to fail */
static CURLcode g_failOptionResult = CURLE_OK;

int Get_Webconfig_URL(char *pString)
{
    strcpy(pString, "https://example.com/config.xml");
    return 0;
}

int Get_Supplementary_URL(char *name, char *pString)
{
    UNUSED(name);
    strcpy(pString, "https://example.com/config.xml");
    return 0;
}

static void copy_opt(char *dst, const char *src)
{
    snprintf(dst, OPT_LEN, "%s", (src != NULL) ? src : "");
}

#if LIBCURL_VERSION_NUM < 0x075500
static void copy_protocols(char *dst, long protocols)
{
    if(protocols == (long) CURLPROTO_HTTPS)
    {
        copy_opt(dst, "https");
    }
    else
    {
        snprintf(dst, OPT_LEN, "other %ld", protocols);
    }
}
#endif

/* every request gets a new handle without any option */
CURL *curl_easy_init(void)
{
    memset(&g_opts, 0, sizeof(g_opts));
    return (CURL *) &g_performCalls;
}

/* returns the queued results in order, CURLE_OK once the queue is used up */
CURLcode curl_easy_perform(CURL *curl)
{
    CURLcode rc = CURLE_OK;

    UNUSED(curl);
    assert_true(g_performCalls < MAX_QUEUED_RESULTS);
    g_perform[g_performCalls] = g_opts;
    if(g_performCalls < g_performResultCount)
    {
        rc = g_performResults[g_performCalls];
    }
    g_performCalls++;
    return rc;
}

CURLcode curl_easy_setopt(CURL *easy, CURLoption option, ...)
{
    va_list args;

    UNUSED(easy);
    if((int) option == g_failOption)
    {
        if(g_failOptionSkip > 0)
        {
            g_failOptionSkip--;
        }
        else
        {
            return g_failOptionResult;
        }
    }

    va_start(args, option);
    switch((int) option)
    {
        case CURLOPT_SSLCERT:
            copy_opt(g_opts.cert, va_arg(args, char *));
            break;
        case CURLOPT_SSLCERTTYPE:
            copy_opt(g_opts.certType, va_arg(args, char *));
            break;
        case CURLOPT_KEYPASSWD:
            copy_opt(g_opts.pass, va_arg(args, char *));
            break;
        case CURLOPT_SSLENGINE:
            copy_opt(g_opts.engine, va_arg(args, char *));
            break;
        case CURLOPT_SSLENGINE_DEFAULT:
            g_opts.engineDefault = va_arg(args, long);
            break;
#if LIBCURL_VERSION_NUM >= 0x075500
        case CURLOPT_PROTOCOLS_STR:
            copy_opt(g_opts.protocols, va_arg(args, char *));
            break;
        case CURLOPT_REDIR_PROTOCOLS_STR:
            copy_opt(g_opts.redirProtocols, va_arg(args, char *));
            break;
#else
        case CURLOPT_PROTOCOLS:
            copy_protocols(g_opts.protocols, va_arg(args, long));
            break;
        case CURLOPT_REDIR_PROTOCOLS:
            copy_protocols(g_opts.redirProtocols, va_arg(args, long));
            break;
#endif
        default:
            break;
    }
    va_end(args);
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
static int g_engineOn = 0;           /* the selector returns an engine */
static int g_selInitFails = 0;       /* rdkcertselector_new() returns NULL */
static int g_selIdx = 0;             /* index of the cert offered next */
static int g_selWaitingStatus = 0;   /* getCert() done, setCurlStatus() not called yet */
static int g_newCalls = 0;
static int g_freeCalls = 0;
static int g_getCalls = 0;
static int g_setCalls = 0;
static char g_selUri[32];
static char g_selPass[8];
static char g_selEngine[] = "mockengine";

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
    /* freeing the selector drops the pending credential */
    g_selWaitingStatus = 0;
    memset(g_selPass, 0, sizeof(g_selPass));
    if(thiscertsel != NULL && *thiscertsel != NULL)
    {
        free(*thiscertsel);
        *thiscertsel = NULL;
    }
}

char *rdkcertselector_getEngine(rdkcertselector_h thiscertsel)
{
    UNUSED(thiscertsel);
    return g_engineOn ? g_selEngine : NULL;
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
    g_engineOn = 0;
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
    g_failOption = -1;
    g_failOptionSkip = 0;
    g_failOptionResult = CURLE_OK;
    memset(&g_opts, 0, sizeof(g_opts));
    memset(g_perform, 0, sizeof(g_perform));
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

/* the cert selector offers certs /mock/cert0, /mock/cert1, ... */
static void assert_cert_path(int attempt, int certIndex)
{
    char expected[OPT_LEN];

    snprintf(expected, sizeof(expected), "/mock/cert%d", certIndex);
    assert_string_equal(g_perform[attempt].cert, expected);   /* file:// scheme removed */
}

/* what the handle must have at every attempt: cert, credential, cert type, engine and https only */
static void assert_mtls_attempt(int attempt, int certIndex)
{
    assert_cert_path(attempt, certIndex);
    assert_string_equal(g_perform[attempt].certType, "P12");
    assert_string_equal(g_perform[attempt].pass, "pw");
    assert_string_equal(g_perform[attempt].protocols, "https");
    assert_string_equal(g_perform[attempt].redirProtocols, "https");
    if(g_engineOn)
    {
        assert_string_equal(g_perform[attempt].engine, "mockengine");
        assert_int_equal(g_perform[attempt].engineDefault, 0);
    }
    else
    {
        assert_string_equal(g_perform[attempt].engine, "");
        assert_int_equal(g_perform[attempt].engineDefault, 1);
    }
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
    assert_mtls_attempt(0, 0);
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
    assert_mtls_attempt(0, 0);
}

/* certificate errors move on to the next certificates in the same request, each attempt uses its own cert */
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
    /* the selector is local to the request: created once, released when the request is done */
    assert_int_equal(g_newCalls, 1);
    assert_int_equal(g_freeCalls, 1);
    assert_mtls_attempt(0, 0);
    assert_mtls_attempt(1, 1);
    assert_mtls_attempt(2, 2);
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
    assert_mtls_attempt(0, 0);

    g_httpCode = 304;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_getCalls, 2);
    assert_int_equal(g_performCalls, 2);
    assert_int_equal(g_setCalls, 2);
    assert_mtls_attempt(1, 0);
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
    for(i = 0; i < LIST_MAX; i++)
    {
        assert_mtls_attempt(i, i);
    }

    g_httpCode = 304;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_getCalls, LIST_MAX + 1);
    assert_int_equal(g_performCalls, LIST_MAX + 1);
    assert_int_equal(g_setCalls, LIST_MAX + 1);
    assert_mtls_attempt(LIST_MAX, 0);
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
    assert_mtls_attempt(LIST_MAX - 1, LIST_MAX - 1);

    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_getCalls, LIST_MAX + 1);
    assert_int_equal(g_performCalls, LIST_MAX + 1);
    assert_int_equal(g_setCalls, LIST_MAX + 1);
    assert_mtls_attempt(LIST_MAX, 0);
}

/* the selector keeps offering certs: the request stops at the attempt limit, the next request starts with a new selector */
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
    assert_mtls_attempt(LIST_MAX, 0);
}

/* the engine of the cert selector is used for the connection, instead of the default engine */
static void test_mtls_engine_from_selector(void **state)
{
    long code = -1;

    UNUSED(state);
    g_engineOn = 1;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_performCalls, 1);
    assert_mtls_attempt(0, 0);
}

/* a cert option or the engine can not be set: nothing is sent, the pending credential is dropped
   by releasing the selector, the next request connects */
static void test_mtls_setup_option_failure(void **state)
{
    static const struct
    {
        int option;
        CURLcode result;
        int engine;
    } cases[] = {
        { (int) CURLOPT_SSLENGINE, CURLE_SSL_ENGINE_NOTFOUND, 1 },
        { (int) CURLOPT_SSLCERTTYPE, CURLE_BAD_FUNCTION_ARGUMENT, 0 },
        { (int) CURLOPT_KEYPASSWD, CURLE_BAD_FUNCTION_ARGUMENT, 0 },
        { (int) CURLOPT_SSLCERT, CURLE_SSL_CERTPROBLEM, 0 }
    };
    size_t i;
    long code;
    int newCalls;

    UNUSED(state);
    for(i = 0; i < (sizeof(cases) / sizeof(cases[0])); i++)
    {
        code = -1;
        reset_mocks();
        g_engineOn = cases[i].engine;
        g_failOption = cases[i].option;
        g_failOptionResult = cases[i].result;
        g_httpCode = 0;
        assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
        assert_int_equal(code, 0);
        assert_int_equal(g_getCalls, 1);
        assert_int_equal(g_performCalls, 0);
        assert_int_equal(g_setCalls, 0);
        assert_int_equal(g_freeCalls, 1);
        assert_int_equal(g_selWaitingStatus, 0);

        /* the released selector is created again by the next request */
        newCalls = g_newCalls;
        g_failOption = -1;
        g_httpCode = 304;
        assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
        assert_int_equal(code, 304);
        assert_int_equal(g_newCalls, newCalls + 1);
        assert_int_equal(g_performCalls, 1);
        assert_int_equal(g_setCalls, 1);
        assert_mtls_attempt(0, 0);
    }
}

/* the first cert fails with a cert error and the options of the next cert can not be set: no connection is made
   with the first cert again or with a half configured one, the selector is released, the next request connects */
static void test_mtls_setup_failure_on_next_cert(void **state)
{
    long code = -1;
    int newCalls;

    UNUSED(state);
    g_certCount = 3;
    g_httpCode = 0;
    queue_result((CURLcode) 58);
    g_failOption = (int) CURLOPT_SSLCERT;
    g_failOptionSkip = 1;       /* the cert of the first attempt is set, the one of the second attempt fails */
    g_failOptionResult = CURLE_SSL_CERTPROBLEM;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 0);
    assert_int_equal(g_getCalls, 2);
    assert_int_equal(g_performCalls, 1);
    assert_int_equal(g_setCalls, 1);
    assert_int_equal(g_freeCalls, 1);
    assert_int_equal(g_selWaitingStatus, 0);
    assert_mtls_attempt(0, 0);

    newCalls = g_newCalls;
    g_failOption = -1;
    g_httpCode = 304;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_newCalls, newCalls + 1);
    assert_int_equal(g_performCalls, 2);
    assert_mtls_attempt(1, 0);
}

/* the https only restriction can not be set: nothing is sent and no cert is taken from the selector */
static void test_mtls_https_only_failure(void **state)
{
    static const int options[] = { (int) OPT_PROTOCOLS, (int) OPT_REDIR_PROTOCOLS };
    size_t i;
    long code;

    UNUSED(state);
    for(i = 0; i < (sizeof(options) / sizeof(options[0])); i++)
    {
        code = -1;
        reset_mocks();
        g_failOption = options[i];
        g_failOptionResult = CURLE_UNKNOWN_OPTION;
        g_httpCode = 0;
        assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
        assert_int_equal(code, 0);
        assert_int_equal(g_getCalls, 0);
        assert_int_equal(g_performCalls, 0);

        g_failOption = -1;
        g_httpCode = 304;
        assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
        assert_int_equal(code, 304);
        assert_int_equal(g_performCalls, 1);
        assert_mtls_attempt(0, 0);
    }
}

/* the default engine is optional: the cert is still presented when it can not be set */
static void test_mtls_default_engine_failure_not_fatal(void **state)
{
    long code = -1;

    UNUSED(state);
    g_failOption = (int) CURLOPT_SSLENGINE_DEFAULT;
    g_failOptionResult = CURLE_NOT_BUILT_IN;
    assert_int_equal(do_sync(&code), WEBCFG_SUCCESS);
    assert_int_equal(code, 304);
    assert_int_equal(g_performCalls, 1);
    assert_int_equal(g_perform[0].engineDefault, 0);
    assert_cert_path(0, 0);
    assert_string_equal(g_perform[0].certType, "P12");
    assert_string_equal(g_perform[0].pass, "pw");
    assert_string_equal(g_perform[0].protocols, "https");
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
        cmocka_unit_test_setup(test_mtls_attempt_limit_reached, test_setup),
        cmocka_unit_test_setup(test_mtls_engine_from_selector, test_setup),
        cmocka_unit_test_setup(test_mtls_setup_option_failure, test_setup),
        cmocka_unit_test_setup(test_mtls_setup_failure_on_next_cert, test_setup),
        cmocka_unit_test_setup(test_mtls_https_only_failure, test_setup),
        cmocka_unit_test_setup(test_mtls_default_engine_failure_not_fatal, test_setup)
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
