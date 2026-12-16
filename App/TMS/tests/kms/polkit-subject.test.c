#include <gio/gio.h>

static void assert_u32(GVariant *dictionary, const char *key, guint32 expected) {
  GVariant *value = g_variant_lookup_value(dictionary, key, G_VARIANT_TYPE_UINT32);
  g_assert_nonnull(value);
  g_assert_cmpuint(g_variant_get_uint32(value), ==, expected);
  g_variant_unref(value);
}

int main(void) {
  GVariantBuilder subject, details;
  g_variant_builder_init(&subject, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&subject, "{sv}", "pid", g_variant_new_uint32(1234));
  g_variant_builder_add(&subject, "{sv}", "uid", g_variant_new_uint32(1000));
  g_variant_builder_add(&subject, "{sv}", "start-time", g_variant_new_uint64(98765));
  g_variant_builder_init(&details, G_VARIANT_TYPE("a{ss}"));

  GVariant *request = g_variant_ref_sink(g_variant_new(
      "((s@a{sv})s@a{ss}us)", "unix-process", g_variant_builder_end(&subject),
      "com.tmos.tms.capture-screen", g_variant_builder_end(&details), 1u, ""));
  GVariant *polkit_subject = g_variant_get_child_value(request, 0);
  GVariant *properties = g_variant_get_child_value(polkit_subject, 1);
  assert_u32(properties, "pid", 1234);
  assert_u32(properties, "uid", 1000);
  GVariant *start_time = g_variant_lookup_value(properties, "start-time", G_VARIANT_TYPE_UINT64);
  g_assert_nonnull(start_time);
  g_assert_cmpuint(g_variant_get_uint64(start_time), ==, 98765);

  GVariantBuilder result_details;
  g_variant_builder_init(&result_details, G_VARIANT_TYPE("a{ss}"));
  GVariant *reply = g_variant_ref_sink(g_variant_new("(@(bba{ss}))",
      g_variant_new("(bb@a{ss})", TRUE, FALSE, g_variant_builder_end(&result_details))));
  g_assert_true(g_variant_is_of_type(reply, G_VARIANT_TYPE("((bba{ss}))")));
  GVariant *result = NULL, *challenge_details = NULL;
  gboolean authorized = FALSE, challenge = FALSE;
  g_variant_get(reply, "(@(bba{ss}))", &result);
  g_variant_get(result, "(bb@a{ss})", &authorized, &challenge, &challenge_details);
  g_assert_true(authorized);
  g_assert_false(challenge);

  g_variant_unref(challenge_details);
  g_variant_unref(result);
  g_variant_unref(reply);
  g_variant_unref(start_time);
  g_variant_unref(properties);
  g_variant_unref(polkit_subject);
  g_variant_unref(request);
  return 0;
}
