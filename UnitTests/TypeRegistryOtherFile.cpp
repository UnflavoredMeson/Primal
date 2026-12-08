// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "TypeRegistryTests.h"

namespace type_registry_test
{

auto registration_seen_from_another_file() -> const u8 *
{
    return &SharedComponent::primal_registration;
}

}
