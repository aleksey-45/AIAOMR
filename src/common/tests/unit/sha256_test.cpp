#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"

TEST_CASE("sha256 matches known vectors", "[common][sha256]") {
    REQUIRE(aiaomr::common::sha256_hex("") ==
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    REQUIRE(aiaomr::common::sha256_hex("abc") ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    REQUIRE(aiaomr::common::sha256_hex(
                "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST_CASE("sha256 handles block boundaries", "[common][sha256]") {
    std::string data(64, 'a');
    const std::string hash = aiaomr::common::sha256_hex(data);
    REQUIRE(hash.size() == 64);
    REQUIRE(hash == aiaomr::common::sha256_hex(data));
    REQUIRE(hash != aiaomr::common::sha256_hex(std::string(65, 'a')));
}
