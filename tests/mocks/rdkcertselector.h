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

/* Minimal declarations of the rdk-cert-config cert selector API, used by the unit tests only.
   The tests provide their own implementation of these functions. */
#ifndef WEBCFG_TEST_RDKCERTSELECTOR_H
#define WEBCFG_TEST_RDKCERTSELECTOR_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    certselectorOk = 0,
    certselectorGeneralFailure = 1,
    certselectorBadPointer = 2,
    certselectorFileError = 3,
    certselectorFileNotFound = 4,
    certselectorBadArgument = 5,
} rdkcertselectorStatus_t;

typedef enum {
    NO_RETRY = 100,
    TRY_ANOTHER = 101,
    RETRY_ERROR = 102,
} rdkcertselectorRetry_t;

#define DEFAULT_CONFIG NULL
#define DEFAULT_HROT NULL
#define LIST_MAX 6

typedef struct rdkcertselector_s rdkcertselector_t;
typedef rdkcertselector_t *rdkcertselector_h;

rdkcertselector_h rdkcertselector_new(const char *certsel_path, const char *hrotprop_path, const char *cert_group);
void rdkcertselector_free(rdkcertselector_h *thiscertsel);
char *rdkcertselector_getEngine(rdkcertselector_h thiscertsel);
rdkcertselectorStatus_t rdkcertselector_getCert(rdkcertselector_h thiscertcel, char **cert_uri, char **cert_pass);
rdkcertselectorRetry_t rdkcertselector_setCurlStatus(rdkcertselector_h thiscertsel, unsigned int curlStat, const char *logEndpoint);

#ifdef __cplusplus
}
#endif

#endif
