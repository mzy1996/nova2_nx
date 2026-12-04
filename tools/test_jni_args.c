/* test_jni_args.c -- host test for source/mc2_jni_args.h.
 *
 *   gcc -I../source test_jni_args.c -o test_jni_args && ./test_jni_args
 *
 * The port reads Java arguments out of a jvalue array by signature, so a
 * wrong answer here is an int read as a pointer inside the engine's address
 * space. These cases are the shapes the engine's own methods have.
 * MIT.
 */
#include <stdio.h>

#include "mc2_jni_args.h"

static int fails;

static void expect_int(const char *what, long got, long want) {
  if (got != want) {
    printf("FAIL %-46s got %ld want %ld\n", what, got, want);
    fails++;
  } else {
    printf("ok   %-46s %ld\n", what, got);
  }
}

static void expect_type(const char *what, char got, char want) {
  if (got != want) {
    printf("FAIL %-46s got '%c' want '%c'\n", what, got ? got : '?', want);
    fails++;
  } else {
    printf("ok   %-46s %c\n", what, got ? got : '.');
  }
}

int main(void) {
  /* the shapes the engine's audio and activity methods have */
  expect_int("sig_argc (II)V", sig_argc("(II)V"), 2);
  expect_int("sig_argc (ILjava/lang/String;)V", sig_argc("(ILjava/lang/String;)V"), 2);
  expect_int("sig_argc (Ljava/lang/String;I)V", sig_argc("(Ljava/lang/String;I)V"), 2);
  expect_int("sig_argc (I[BI)V", sig_argc("(I[BI)V"), 3);
  expect_int("sig_argc ()V", sig_argc("()V"), 0);
  expect_int("sig_argc (IILjava/lang/String;F)V", sig_argc("(IILjava/lang/String;F)V"), 4);
  expect_int("sig_argc bad input", sig_argc("no parens"), 0);
  expect_int("sig_argc NULL", sig_argc(NULL), 0);

  expect_type("type 0 of (ILjava/lang/String;)V", arg_type_at("(ILjava/lang/String;)V", 0), 'I');
  expect_type("type 1 of (ILjava/lang/String;)V", arg_type_at("(ILjava/lang/String;)V", 1), 'L');
  expect_type("type 0 of (Ljava/lang/String;I)V", arg_type_at("(Ljava/lang/String;I)V", 0), 'L');
  expect_type("type 1 of (Ljava/lang/String;I)V", arg_type_at("(Ljava/lang/String;I)V", 1), 'I');
  expect_type("type 0 of (I[BI)V (array is L)", arg_type_at("(I[BI)V", 0), 'I');
  expect_type("type 1 of (I[BI)V (array is L)", arg_type_at("(I[BI)V", 1), 'L');
  expect_type("type 2 of (I[BI)V", arg_type_at("(I[BI)V", 2), 'I');
  expect_type("type of out-of-range index", arg_type_at("(I)V", 5), 0);
  expect_type("type of negative index", arg_type_at("(I)V", -1), 0);
  expect_type("type 3 of (IILjava/lang/String;F)V", arg_type_at("(IILjava/lang/String;F)V", 3), 'F');

  expect_int("first I in (II)V", arg_index_of("(II)V", 'I'), 0);
  expect_int("first I in (Ljava/lang/String;I)V", arg_index_of("(Ljava/lang/String;I)V", 'I'), 1);
  expect_int("first L in (IILjava/lang/String;F)V",
             arg_index_of("(IILjava/lang/String;F)V", 'L'), 2);
  expect_int("first L in ([II)V (array counts as L)", arg_index_of("([II)V", 'L'), 0);
  expect_int("first F in (IILjava/lang/String;F)V", arg_index_of("(IILjava/lang/String;F)V", 'F'), 3);
  expect_int("absent kind", arg_index_of("(II)V", 'L'), -1);

  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails != 0;
}
