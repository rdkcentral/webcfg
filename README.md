## Origin

This repository is based on the original
[webcfg](https://github.com/xmidt-org/webcfg) source code
maintained under the xmidt-org organization. The code was copied into the
rdkcentral organization, where ongoing maintenance and development now take place.

- Original project: https://github.com/xmidt-org/webcfg
- Current repository: https://github.com/rdkcentral/webcfg

[![Build Status](https://github.com/rdkcentral/webcfg/workflows/CI/badge.svg)](https://github.com/rdkcentral/webcfg/actions)
[![Apache V2 License](http://img.shields.io/badge/license-Apache%20V2-blue.svg)](https://github.com/rdkcentral/webcfg/blob/develop/LICENSE)

# Building and Testing Instructions

```
mkdir build
cd build
cmake ..
make
make test
```

# To run webconfig as a standalone binary

```
mkdir build
cd build
cmake .. -DWEBCONFIG_BIN_SUPPORT:BOOL=true
make
make test
```

# Mutual TLS to the config server

When built with `-DRDK_CERT_SELECTOR=ON`, the config server request presents a client certificate selected by the RDK cert selector ([rdk-cert-config](https://github.com/rdkcentral/rdk-cert-config)) for the `MTLS` usage group. The certificates, their order and the OpenSSL engine come from the platform cert selector configuration. On a certificate error the request is retried with the next available certificate. The request and its redirects are restricted to https, and nothing is sent when the client certificate is not available or cannot be configured. Related logs are prefixed with `mTLS`.
