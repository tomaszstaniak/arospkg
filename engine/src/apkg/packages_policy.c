/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Tomasz Staniak
 *
 * The trust policy of AROS Packages for applications: the file
 * policy-apps.json published with the repository. It is part of the programs
 * because an update from arospkg 0.8 replaces only the programs, and the
 * drawer it takes over needs the policy at once. Public keys only. The
 * archive builder checks that it equals the published file. */
#include "internal.h"
const char ak_packages_policy[] =
    "{\"body\":{\"authorities\":[{\"id\":\"fe83988c3db200517210a82e2ff40055\",\"keys\":"
    "[{\"algorithm\":\"ed25519\",\"public_key\":\"e048255d7961961c2c82123bba5e790673"
    "2f9fe077658d589c671689fe0b5c98\"}]}],\"channels\":[{\"id\":\"091dcba5ce29888f9"
    "f28970319dac1df\",\"keys\":[{\"algorithm\":\"ed25519\",\"public_key\":\"52a655f374"
    "64b58397ff3c868d77039c888ac90b7e08d5c01cab4c5e7929d149\"}]},{\"id\":\"1ad43a"
    "220c710b67ae08b208565ee4c4\",\"keys\":[{\"algorithm\":\"ed25519\",\"public_key\":"
    "\"52a655f37464b58397ff3c868d77039c888ac90b7e08d5c01cab4c5e7929d149\"}]},{\""
    "id\":\"5d44a62bbfc63494fbf5b8bc488439f9\",\"keys\":[{\"algorithm\":\"ed25519\",\"p"
    "ublic_key\":\"52a655f37464b58397ff3c868d77039c888ac90b7e08d5c01cab4c5e7929"
    "d149\"}]},{\"id\":\"8ae8d6d0bcfed28a6460bf6ce549525b\",\"keys\":[{\"algorithm\":\""
    "ed25519\",\"public_key\":\"52a655f37464b58397ff3c868d77039c888ac90b7e08d5c01"
    "cab4c5e7929d149\"}]}]},\"format\":\"apkg-json-1\",\"requires\":[],\"schema\":\"1\","
    "\"type\":\"policy\"}";
