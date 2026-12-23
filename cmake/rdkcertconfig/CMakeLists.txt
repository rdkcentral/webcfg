##########################################################################
# Copyright 2026 Comcast Cable Communications Management, LLC
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
##########################################################################

# Non-Yocto (desktop / CI) build of the rdk-cert-config cert selector library.
# Yocto builds use the rdkcertconfig recipe instead, this file is not used there.
#
# RDKCERTCONFIG_SRC is the rdk-cert-config source tree. The selector is built together with the
# stub rdkconfig API of that repository (no secure credential storage, it only makes the
# selector build and link on a desktop).
cmake_minimum_required(VERSION 2.8.7)
project(rdkcertconfig C)

if (NOT RDKCERTCONFIG_SRC)
message(FATAL_ERROR "RDKCERTCONFIG_SRC is not set")
endif ()

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -std=gnu11 -Wall -Os -D_GNU_SOURCE=1")

include_directories(${RDKCERTCONFIG_SRC}/CertSelector/include
                    ${RDKCERTCONFIG_SRC}/RdkConfigApi/include)

add_library(RdkCertSelector SHARED
            ${RDKCERTCONFIG_SRC}/CertSelector/src/rdkcertselector.c
            ${RDKCERTCONFIG_SRC}/RdkConfigApi/src/rdkconfig.c)

install(TARGETS RdkCertSelector DESTINATION lib)
install(FILES ${RDKCERTCONFIG_SRC}/CertSelector/include/rdkcertselector.h
              ${RDKCERTCONFIG_SRC}/RdkConfigApi/include/rdkconfig.h
        DESTINATION include)
