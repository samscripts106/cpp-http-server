#include <gtest/gtest.h>
#include "router/Router.hpp"

// Test 1: Verify that a registered GET route executes its handler
TEST(RouterTests, MatchesRegisteredGetRoute) {
    Router router;

    router.registerRoute("GET", "/hello", [](const HttpRequest& request) {
        HttpResponse response;
        response.body = "Hello GET";
        return response;
    });

    HttpRequest request;
    request.method = "GET";
    request.path = "/hello";

    HttpResponse response = router.route(request);

    EXPECT_EQ(response.status_code, 200);
    EXPECT_EQ(response.body, "Hello GET");
}

// Test 2: Verify that a registered POST route executes its handler
TEST(RouterTests, MatchesRegisteredPostRoute) {
    Router router;

    router.registerRoute("POST", "/hello", [](const HttpRequest& request) {
        HttpResponse response;
        response.body = "Hello POST";
        return response;
    });

    HttpRequest request;
    request.method = "POST";
    request.path = "/hello";

    HttpResponse response = router.route(request);

    EXPECT_EQ(response.status_code, 200);
    EXPECT_EQ(response.body, "Hello POST");
}

// Test 3: Verify that an unknown path returns 404
TEST(RouterTests, Returns404ForUnknownPath) {
    Router router;

    HttpRequest request;
    request.method = "GET";
    request.path = "/unknown";

    HttpResponse response = router.route(request);

    EXPECT_EQ(response.status_code, 404);
    EXPECT_EQ(response.status_message, "Not Found");
}

// Test 4: Verify that a method mismatch returns 404
TEST(RouterTests, Returns404ForMethodMismatch) {
    Router router;

    router.registerRoute("GET", "/hello", [](const HttpRequest& request) {
        HttpResponse response;
        response.body = "Hello";
        return response;
    });

    HttpRequest request;
    request.method = "POST";
    request.path = "/hello";

    HttpResponse response = router.route(request);

    EXPECT_EQ(response.status_code, 404);
    EXPECT_EQ(response.status_message, "Not Found");
}