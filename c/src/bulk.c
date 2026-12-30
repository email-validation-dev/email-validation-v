/* Bulk jobs: create, get, start, cancel, wait, results (whole and streamed) and download with resume. */
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
/* macOS hides O_NOFOLLOW (POSIX.1-2008) under _POSIX_C_SOURCE unless this is set; before any system header */
#define _DARWIN_C_SOURCE 1
#endif
#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if !defined(O_NOFOLLOW) || !defined(O_CLOEXEC)
#error "The bulk download needs O_NOFOLLOW and O_CLOEXEC (POSIX.1-2008) to open its partial file safely."
#endif

#define CHECK_OUT(c, out, err)                                                                                         \
  do {                                                                                                                 \
    if (err != NULL) {                                                                                                 \
      *err = NULL;                                                                                                     \
    }                                                                                                                  \
    if (c == NULL || out == NULL) {                                                                                    \
      return ev_fail_arg(err, NULL, "client and out must not be NULL");                                                \
    }                                                                                                                  \
    *out = NULL;                                                                                                       \
  } while (0)

/* ^job_[0-9A-Za-z]{22}$ on the whole string (a trailing newline fails). */
static bool valid_job_id(const char *id) {
  if (id == NULL || strncmp(id, "job_", 4) != 0) {
    return false;
  }
  for (size_t i = 4; i < 26; i++) {
    char ch = id[i];
    if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'))) {
      return false; /* also stops at the terminating NUL of a short id */
    }
  }
  return id[26] == '\0';
}

static emailval_kind bad_job_id(emailval_client *c, emailval_error **err) {
  return ev_fail(err, c->a, EMAILVAL_ERR_INVALID_REQUEST, 0, EMAILVAL_CODE_INVALID_REQUEST, EV_MSG_BAD_JOB_ID, NULL,
                 false, 0);
}

static emailval_kind job_call(emailval_client *c, ev_call *call, const emailval_call_options *opts,
                              emailval_bulk_job **out, emailval_error **err) {
  ev_answer ans;
  emailval_kind k = ev_send(c, call, opts, false, &ans, err);
  if (k == EMAILVAL_OK) {
    k = ev_decode_answer(c, &ans, EV_MODEL_JOB, (void **)out, err);
    ev_buf_free(&ans.body);
    ev_response_clear(&ans.res);
  }
  ev_call_free(call);
  return k;
}

static emailval_kind job_op(emailval_client *c, const char *method, const char *job_id, const char *suffix,
                            const emailval_call_options *opts, emailval_bulk_job **out, emailval_error **err) {
  if (!valid_job_id(job_id)) {
    return bad_job_id(c, err);
  }
  ev_call call;
  ev_call_init(&call, c->a, method, "/v1/bulk/");
  ev_buf_puts(&call.path, job_id); /* checked above: letters, digits and "_" only */
  ev_buf_puts(&call.path, suffix);
  return job_call(c, &call, opts, out, err);
}

emailval_kind emailval_bulk_get(emailval_client *c, const char *job_id, const emailval_call_options *opts,
                                emailval_bulk_job **out, emailval_error **err) {
  CHECK_OUT(c, out, err);
  return job_op(c, "GET", job_id, "", opts, out, err);
}

emailval_kind emailval_bulk_start(emailval_client *c, const char *job_id, const emailval_call_options *opts,
                                  emailval_bulk_job **out, emailval_error **err) {
  CHECK_OUT(c, out, err);
  return job_op(c, "POST", job_id, "/start", opts, out, err);
}

emailval_kind emailval_bulk_cancel(emailval_client *c, const char *job_id, const emailval_call_options *opts,
                                   emailval_bulk_job **out, emailval_error **err) {
  CHECK_OUT(c, out, err);
  return job_op(c, "DELETE", job_id, "", opts, out, err);
}

/* ---- create ---- */

static const char *flag_text(emailval_flag f) {
  return f == EMAILVAL_UNSET ? NULL : (f == EMAILVAL_TRUE ? "true" : "false");
}

/* Reads a whole file or stream into b; false when it fails. */
static bool read_path(const char *path, ev_buf *b) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return false;
  }
  unsigned char chunk[65536];
  size_t n;
  while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) {
    ev_buf_append(b, chunk, n);
  }
  bool ok = !ferror(f) && !b->failed;
  fclose(f);
  return ok;
}

static bool read_stream(emailval_read_fn fn, void *ctx, ev_buf *b) {
  unsigned char chunk[65536];
  for (;;) {
    ptrdiff_t n = fn(ctx, chunk, sizeof chunk);
    if (n == 0) {
      return !b->failed;
    }
    if (n < 0 || (size_t)n > sizeof chunk) {
      return false;
    }
    ev_buf_append(b, chunk, (size_t)n);
    if (b->failed) {
      return false;
    }
  }
}

#define KEY_BYTES 16

/* 1 to 255 characters from '!' to '~' (a line break would add a header). */
static bool valid_key(const char *key) {
  size_t n = 0;
  while (n < 256 && key[n] >= '!' && key[n] <= '~') {
    n++;
  }
  return n >= 1 && n <= 255 && key[n] == '\0';
}

/* A new random Idempotency-Key from the system's secure random source; false when it cannot be read. */
static bool random_key(char out[2 * KEY_BYTES + 1]) {
  unsigned char bytes[KEY_BYTES];
  size_t got = 0;
  int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return false;
  }
  while (got < sizeof bytes) {
    ssize_t n = read(fd, bytes + got, sizeof bytes - got);
    if (n > 0) {
      got += (size_t)n;
    } else if (n == 0 || errno != EINTR) {
      break;
    }
  }
  close(fd);
  static const char hex[] = "0123456789abcdef";
  for (size_t i = 0; i < got; i++) {
    out[2 * i] = hex[bytes[i] >> 4];
    out[2 * i + 1] = hex[bytes[i] & 15];
  }
  out[2 * got] = '\0';
  return got == sizeof bytes;
}

emailval_kind emailval_bulk_create(emailval_client *c, const emailval_bulk_create_params *p,
                                   const emailval_call_options *opts, emailval_bulk_job **out, emailval_error **err) {
  CHECK_OUT(c, out, err);
  if (p == NULL) {
    return ev_fail_arg(err, c->a, "Pass exactly one of emails, file, file_path or file_reader.");
  }
  int given = (p->emails != NULL) + (p->file != NULL) + (p->file_path != NULL) + (p->file_reader != NULL);
  if (given != 1) {
    return ev_fail_arg(err, c->a, "Pass exactly one of emails, file, file_path or file_reader.");
  }
  const char *content_type = p->content_type != NULL ? p->content_type : EMAILVAL_CONTENT_TYPE_CSV;
  if (!ev_streq(content_type, EMAILVAL_CONTENT_TYPE_CSV) && !ev_streq(content_type, EMAILVAL_CONTENT_TYPE_TEXT)) {
    return ev_fail_arg(err, c->a, "content_type must be text/csv or text/plain.");
  }
  if (p->column_index != 0 && p->column_name != NULL) {
    return ev_fail_arg(err, c->a, "Set at most one of column_index and column_name.");
  }
  if (p->idempotency_key != NULL && !valid_key(p->idempotency_key)) {
    return ev_fail_arg(err, c->a, "idempotency_key must be 1 to 255 visible ASCII characters without spaces.");
  }
  char key[2 * KEY_BYTES + 1];
  if (p->idempotency_key == NULL && !random_key(key)) {
    return ev_fail_arg(err, c->a, "No random key: /dev/urandom could not be read. Set idempotency_key.");
  }
  ev_buf body;
  ev_buf_init(&body, c->a);
  ev_call call;
  ev_call_init(&call, c->a, "POST", "/v1/bulk");
  call.idempotency_key = p->idempotency_key != NULL ? p->idempotency_key : key;
  if (p->column_index != 0) {
    char col[16];
    ev_snprintf(col, sizeof col, "%d", p->column_index);
    ev_call_query(&call, "column", col);
  }
  ev_call_query(&call, "column", p->column_name);
  ev_call_query(&call, "has_header", flag_text(p->has_header));
  ev_call_query(&call, "start", flag_text(p->start));
  ev_call_query(&call, "webhook_endpoint_id", p->webhook_endpoint_id);
  call.has_body = true;
  if (p->emails != NULL) {
    ev_buf_puts(&body, "{\"emails\":[");
    for (size_t i = 0; i < p->email_count; i++) {
      if (p->emails[i] == NULL) {
        ev_buf_free(&body);
        ev_call_free(&call);
        return ev_fail_arg(err, c->a, "emails must not hold NULL.");
      }
      if (i > 0) {
        ev_buf_putc(&body, ',');
      }
      ev_json_write_string(&body, p->emails[i], strlen(p->emails[i]));
    }
    ev_buf_puts(&body, "]}");
    call.content_type = "application/json";
  } else {
    call.content_type = content_type;
    call.transfer = true;
    if (p->file != NULL) {
      call.body = p->file; /* borrowed: never copied */
      call.body_len = p->file_len;
    } else {
      bool ok = p->file_path != NULL ? read_path(p->file_path, &body)
                                     : read_stream(p->file_reader, p->file_reader_ctx, &body);
      if (!ok) {
        bool oom = body.failed;
        ev_buf_free(&body);
        ev_call_free(&call);
        return oom ? ev_fail_oom(err, c->a) : ev_fail_arg(err, c->a, "The file could not be read.");
      }
    }
  }
  if (body.failed || call.path.failed) {
    ev_buf_free(&body);
    ev_call_free(&call);
    return ev_fail_oom(err, c->a);
  }
  if (call.body == NULL) {
    call.body = body.data;
    call.body_len = body.len;
  }
  emailval_kind k = job_call(c, &call, opts, out, err);
  if (body.data != NULL) {
    ev_secure_zero(body.data, body.len); /* the addresses */
  }
  ev_buf_free(&body);
  return k;
}

/* ---- results ---- */

/* The filter query value: "all" or one status, or a non-empty list of statuses joined with commas. */
static emailval_kind filter_param(emailval_client *c, const char *filter, const char *const *filters, size_t count,
                                  ev_buf *out, emailval_error **err) {
  if (filter != NULL && filters != NULL) {
    return ev_fail_arg(err, c->a, "Set filter or filters, not both.");
  }
  if (filter != NULL) {
    if (!ev_streq(filter, EMAILVAL_FILTER_ALL) && !emailval_is_status(filter)) {
      return ev_fail_arg(err, c->a, "The results filter must be \"all\" or one of the five statuses.");
    }
    ev_buf_puts(out, filter);
    return EMAILVAL_OK;
  }
  if (filters != NULL) {
    if (count == 0) {
      return ev_fail_arg(err, c->a, "The results filter list is empty (leave filters NULL for all rows).");
    }
    for (size_t i = 0; i < count; i++) {
      if (!emailval_is_status(filters[i])) {
        return ev_fail_arg(err, c->a, "A results filter list holds only the five statuses (not \"all\").");
      }
      if (i > 0) {
        ev_buf_putc(out, ',');
      }
      ev_buf_puts(out, filters[i]);
    }
  }
  return EMAILVAL_OK;
}

static emailval_kind results_call(emailval_client *c, const char *job_id, const char *filter,
                                  const char *const *filters, size_t filter_count, const char *columns,
                                  emailval_flag escape, ev_call *call, emailval_error **err) {
  if (!valid_job_id(job_id)) {
    return bad_job_id(c, err);
  }
  ev_buf f;
  ev_buf_init(&f, c->a);
  emailval_kind k = filter_param(c, filter, filters, filter_count, &f, err);
  if (k != EMAILVAL_OK) {
    ev_buf_free(&f);
    return k;
  }
  if (f.failed) {
    ev_buf_free(&f);
    return ev_fail_oom(err, c->a);
  }
  ev_call_init(call, c->a, "GET", "/v1/bulk/");
  ev_buf_puts(&call->path, job_id);
  ev_buf_puts(&call->path, "/results");
  if (f.len > 0) {
    ev_call_query(call, "filter", (const char *)f.data);
  }
  ev_buf_free(&f);
  ev_call_query(call, "columns", columns);
  ev_call_query(call, "escape_formulas", flag_text(escape));
  call->accept = "text/csv";
  call->transfer = true;
  return EMAILVAL_OK;
}

static emailval_kind range_refused(emailval_client *c, ev_answer *ans, emailval_error **err) {
  int status = ans->res.status;
  emailval_kind k = ev_fail(err, c->a, EMAILVAL_ERR_INVALID_REQUEST, status, EMAILVAL_CODE_INVALID_REQUEST,
                            EV_MSG_RANGE_REFUSED, ev_response_header(&ans->res, "X-Request-Id"), false, 0);
  ev_answer_close(ans); /* unread: the refused answer can be the whole file */
  return k;
}

struct emailval_results_stream {
  ev_answer ans;
};

emailval_kind emailval_bulk_results_open(emailval_client *c, const char *job_id, const emailval_results_options *o,
                                         const emailval_call_options *opts, emailval_results_stream **out,
                                         emailval_error **err) {
  CHECK_OUT(c, out, err);
  emailval_results_options none = {0};
  if (o == NULL) {
    o = &none;
  }
  ev_call call;
  emailval_kind k =
      results_call(c, job_id, o->filter, o->filters, o->filter_count, o->columns, o->escape_formulas, &call, err);
  if (k != EMAILVAL_OK) {
    return k;
  }
  call.range = o->range;
  emailval_results_stream *s = ev_calloc(c->a, 1, sizeof *s);
  if (s == NULL) {
    ev_call_free(&call);
    return ev_fail_oom(err, c->a);
  }
  k = ev_send(c, &call, opts, true, &s->ans, err);
  ev_call_free(&call);
  if (k != EMAILVAL_OK) {
    emailval_free(s);
    return k;
  }
  if (o->range != NULL && s->ans.res.status != 206) {
    k = range_refused(c, &s->ans, err);
    emailval_free(s);
    return k;
  }
  *out = s;
  return EMAILVAL_OK;
}

emailval_kind emailval_results_stream_read(emailval_results_stream *s, unsigned char *buf, size_t size, size_t *nread,
                                           emailval_error **err) {
  if (err != NULL) {
    *err = NULL;
  }
  if (s == NULL || nread == NULL || (buf == NULL && size > 0)) {
    return ev_fail_arg(err, NULL, "stream, buf and nread must not be NULL");
  }
  return ev_answer_read(&s->ans, buf, size, nread, err);
}

void emailval_results_stream_close(emailval_results_stream *s) {
  if (s != NULL) {
    ev_answer_close(&s->ans);
    emailval_free(s);
  }
}

emailval_kind emailval_bulk_results(emailval_client *c, const char *job_id, const emailval_results_options *o,
                                    const emailval_call_options *opts, unsigned char **out, size_t *out_len,
                                    emailval_error **err) {
  CHECK_OUT(c, out, err);
  emailval_results_stream *s;
  emailval_kind k = emailval_bulk_results_open(c, job_id, o, opts, &s, err);
  if (k != EMAILVAL_OK) {
    return k;
  }
  ev_buf b;
  ev_buf_init(&b, c->a);
  unsigned char chunk[65536];
  for (;;) {
    size_t n;
    k = emailval_results_stream_read(s, chunk, sizeof chunk, &n, err);
    if (k != EMAILVAL_OK || n == 0) {
      break;
    }
    if (b.len + n > EV_MAX_RESULTS_BODY) {
      k = ev_fail(err, c->a, EMAILVAL_ERR_EMAIL_VALIDATION, s->ans.res.status, EMAILVAL_CODE_UNEXPECTED_RESPONSE,
                  EV_MSG_TOO_LARGE, ev_response_header(&s->ans.res, "X-Request-Id"), false, 0);
      break;
    }
    ev_buf_append(&b, chunk, n);
    if (b.failed) {
      k = ev_fail_oom(err, c->a);
      break;
    }
  }
  emailval_results_stream_close(s);
  if (k != EMAILVAL_OK) {
    ev_buf_free(&b);
    return k;
  }
  size_t len;
  *out = (unsigned char *)ev_buf_take(&b, &len);
  if (*out == NULL) {
    return ev_fail_oom(err, c->a);
  }
  if (out_len != NULL) {
    *out_len = len;
  }
  return EMAILVAL_OK;
}

/* ---- download ---- */

static emailval_kind file_error(emailval_client *c, emailval_error **err) {
  return ev_fail(err, c->a, EMAILVAL_ERR_INVALID_REQUEST, 0, EMAILVAL_CODE_INVALID_REQUEST, EV_MSG_FILE_FAILED, NULL,
                 false, 0);
}

/* Of the single statuses the API serves only these in parts: catch_all and disposable share one stored file, so either
 * alone is answered with the whole file, built on the fly. */
static bool ranged_status(const char *status) {
  return ev_streq(status, EMAILVAL_STATUS_VALID) || ev_streq(status, EMAILVAL_STATUS_INVALID) ||
         ev_streq(status, EMAILVAL_STATUS_UNKNOWN);
}

static bool resumable(const emailval_download_options *o) {
  if (o->columns != NULL && !ev_streq(o->columns, EMAILVAL_COLUMNS_ORIGINAL)) {
    return false;
  }
  if (o->filters != NULL) {
    /* one status in a list is the same shape as filter (as in the Go SDK); several cannot be served in parts */
    return o->filter_count == 1 && ranged_status(o->filters[0]) && o->escape_formulas == EMAILVAL_FALSE;
  }
  if (o->filter == NULL || ev_streq(o->filter, EMAILVAL_FILTER_ALL)) {
    return true;
  }
  return ranged_status(o->filter) && o->escape_formulas == EMAILVAL_FALSE;
}

/* Copies the open body into f; read failures are returned as they are (the partial file stays). */
static emailval_kind write_body(emailval_client *c, ev_answer *ans, FILE *f, int64_t *written, emailval_error **err) {
  unsigned char chunk[65536];
  *written = 0;
  for (;;) {
    size_t n;
    emailval_kind k = ev_answer_read(ans, chunk, sizeof chunk, &n, err);
    if (k != EMAILVAL_OK) {
      return k;
    }
    if (n == 0) {
      return EMAILVAL_OK;
    }
    if (fwrite(chunk, 1, n, f) != n) {
      return file_error(c, err);
    }
    *written += (int64_t)n;
  }
}

/* ---- the partial file: never opened through a link, continued only when it is this user's own ----
 *
 * The partial file is checked with lstat before any request: a symbolic link, directory, FIFO or anything else but a
 * regular file at its name is refused, and nothing it points to is read or written. Only a partial file this user owns
 * with one name (one hard link) is continued; any other regular file there is replaced. Every open carries
 * O_NOFOLLOW; a new partial file is created by this call alone (O_CREAT | O_EXCL, mode 0600), one left by an older
 * version is tightened to 0600 when continued, and before the append and before the move the file is checked to be
 * the same one (st_dev / st_ino, one name). The library is POSIX only: there is no Windows build. */

typedef struct part_id {
  dev_t dev;
  ino_t ino;
} part_id;

bool ev_part_continuable(const struct stat *st, unsigned long euid) {
  return S_ISREG(st->st_mode) && st->st_nlink == 1 && (unsigned long)st->st_uid == euid;
}

/* The same file as id, with one name. */
static bool same_part(const struct stat *st, const part_id *id) {
  return S_ISREG(st->st_mode) && st->st_dev == id->dev && st->st_ino == id->ino && st->st_nlink == 1;
}

/* The partial file's own lstat before any request (*found false when there is none); anything but a regular file
 * at its name is refused. */
static emailval_kind find_part(emailval_client *c, const char *part, struct stat *st, bool *found,
                               emailval_error **err) {
  *found = false;
  if (lstat(part, st) != 0) {
    return errno == ENOENT ? EMAILVAL_OK : file_error(c, err);
  }
  if (!S_ISREG(st->st_mode)) {
    return ev_fail_arg(err, c->a, "The download's partial file is not a regular file: remove it.");
  }
  *found = true;
  return EMAILVAL_OK;
}

/* The checked partial file, opened to append: never through a link (O_NOFOLLOW; O_NONBLOCK so a FIFO put there
 * cannot block the open), and only the very file checked before the request, still of the size checked. */
static FILE *open_append(const char *part, const part_id *id, int64_t size) {
  int fd = open(part, O_WRONLY | O_APPEND | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    return NULL;
  }
  struct stat st;
  /* a partial file left by an older version: readable by its owner only from now on */
  if (fstat(fd, &st) != 0 || !same_part(&st, id) || (int64_t)st.st_size != size || fchmod(fd, 0600) != 0) {
    close(fd);
    return NULL;
  }
  FILE *f = fdopen(fd, "ab");
  if (f == NULL) {
    close(fd);
  }
  return f;
}

/* A new partial file of this call's own, readable by its owner only: whatever sits at its name is removed first (a
 * link itself, never what it points to), and the exclusive create fails rather than open a name that came back. */
static FILE *open_create(const char *part, part_id *id) {
  if (unlink(part) != 0 && errno != ENOENT) {
    return NULL;
  }
  int fd = open(part, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
  if (fd < 0) {
    return NULL;
  }
  struct stat st;
  if (fstat(fd, &st) != 0) {
    close(fd);
    return NULL;
  }
  id->dev = st.st_dev;
  id->ino = st.st_ino;
  FILE *f = fdopen(fd, "wb");
  if (f == NULL) {
    close(fd);
  }
  return f;
}

/* The partial file is still the file this call wrote or checked (never a link): its lstat in *st. */
static bool checked_part(const char *part, const part_id *id, struct stat *st) {
  return lstat(part, st) == 0 && same_part(st, id);
}

/* Writes the open body into f (from open_append or open_create; NULL when that open failed) and closes it. */
static emailval_kind write_part(emailval_client *c, ev_answer *ans, FILE *f, emailval_error **err) {
  if (f == NULL) {
    return file_error(c, err);
  }
  int64_t written;
  emailval_kind k = write_body(c, ans, f, &written, err);
  if (fclose(f) != 0 && k == EMAILVAL_OK) {
    return file_error(c, err);
  }
  return k;
}

/* The shape in the partial file's name: <filter>-<columns>-<escaping>, e.g. all-original-escaped or
 * valid+catch_all-email_only-raw. The options are already checked. */
static void shape_key(const emailval_download_options *o, ev_buf *out) {
  if (o->filters != NULL) {
    for (size_t i = 0; i < o->filter_count; i++) {
      if (i > 0) {
        ev_buf_putc(out, '+');
      }
      ev_buf_puts(out, o->filters[i]);
    }
  } else {
    ev_buf_puts(out, o->filter != NULL ? o->filter : EMAILVAL_FILTER_ALL);
  }
  bool original = o->columns == NULL || ev_streq(o->columns, EMAILVAL_COLUMNS_ORIGINAL);
  ev_buf_puts(out, original ? "-original" : "-email_only");
  ev_buf_puts(out, o->escape_formulas == EMAILVAL_FALSE ? "-raw" : "-escaped");
}

/* Reads 1 to 18 ASCII digits at *s (no sign, no space) and moves *s past them. */
static bool read_digits(const char **s, int64_t *out) {
  int64_t v = 0;
  int count = 0;
  while (**s >= '0' && **s <= '9') {
    if (++count > 18) {
      return false;
    }
    v = v * 10 + (**s - '0');
    (*s)++;
  }
  *out = v;
  return count > 0;
}

/* A 206 Content-Range "bytes <start>-<last>/<total>" that starts at size; its total in *total. */
static bool continues_at(const char *content_range, int64_t size, int64_t *total) {
  if (content_range == NULL || strncmp(content_range, "bytes ", 6) != 0) {
    return false;
  }
  const char *s = content_range + 6;
  int64_t start, last;
  if (!read_digits(&s, &start) || *s++ != '-' || !read_digits(&s, &last) || *s++ != '/' || !read_digits(&s, total) ||
      *s != '\0') {
    return false;
  }
  return start == size && last >= start && *total > last;
}

/* Settles the destination before any request: a symbolic link at path is followed through every link (realpath), so
 * the partial file sits beside the real file and the move replaces the link's target, never the link; a link that does
 * not resolve (dangling, a loop) is the file error; a directory, FIFO or device is refused. *dest gets path or the
 * resolved path. */
static emailval_kind settle_destination(emailval_client *c, const char *path, ev_buf *dest, emailval_error **err) {
  struct stat st;
  if (lstat(path, &st) != 0) {
    if (errno != ENOENT) {
      return file_error(c, err);
    }
    ev_buf_puts(dest, path); /* nothing there yet */
    return dest->failed ? ev_fail_oom(err, c->a) : EMAILVAL_OK;
  }
  if (S_ISLNK(st.st_mode)) {
    char *resolved = realpath(path, NULL);
    if (resolved == NULL) {
      return file_error(c, err);
    }
    ev_buf_puts(dest, resolved);
    free(resolved);
    if (dest->failed) {
      return ev_fail_oom(err, c->a);
    }
    if (stat((const char *)dest->data, &st) != 0) {
      return file_error(c, err);
    }
  } else {
    ev_buf_puts(dest, path);
    if (dest->failed) {
      return ev_fail_oom(err, c->a);
    }
  }
  if (S_ISDIR(st.st_mode)) {
    return ev_fail_arg(err, c->a, "The download path is a directory.");
  }
  if (!S_ISREG(st.st_mode)) {
    return ev_fail_arg(err, c->a, "The download path is not a regular file.");
  }
  return EMAILVAL_OK;
}

/* Moves the complete partial file onto dest. It is opened without following a link and checked to be the file this
 * call wrote or checked; it gets the permission bits of a regular file at dest, else 0600 (owner, group and extended
 * attributes are not copied); and it is checked again just before the move. */
static emailval_kind move_part(emailval_client *c, const char *part, const part_id *id, const char *dest,
                               emailval_error **err) {
  struct stat st;
  mode_t mode = stat(dest, &st) == 0 && S_ISREG(st.st_mode) ? (mode_t)(st.st_mode & 07777) : (mode_t)0600;
  int fd = open(part, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    return file_error(c, err);
  }
  bool ok = fstat(fd, &st) == 0 && same_part(&st, id) && fchmod(fd, mode) == 0;
  close(fd);
  if (!ok || !checked_part(part, id, &st) || rename(part, dest) != 0) {
    return file_error(c, err);
  }
  return EMAILVAL_OK;
}

/* An answer that does not continue the partial file. The body is not read. */
static emailval_kind part_mismatch(emailval_client *c, ev_answer *ans, emailval_error **err) {
  return ev_fail(err, c->a, EMAILVAL_ERR_EMAIL_VALIDATION, ans->res.status, EMAILVAL_CODE_UNEXPECTED_RESPONSE,
                 EV_MSG_PART_MISMATCH, ev_response_header(&ans->res, "X-Request-Id"), false, 0);
}

/* The error of a 416 that is not "already complete", from at most 64 KiB of its body. */
static emailval_kind range_error(emailval_client *c, ev_answer *ans, emailval_error **err) {
  ev_buf body;
  ev_buf_init(&body, c->a);
  unsigned char chunk[4096];
  while (body.len < 65536) {
    size_t n;
    emailval_error *ignored = NULL;
    if (ev_answer_read(ans, chunk, sizeof chunk, &n, &ignored) != EMAILVAL_OK || n == 0) {
      emailval_error_free(ignored);
      break;
    }
    ev_buf_append(&body, chunk, n);
  }
  emailval_kind k = ev_error_from_answer(c, ans->res.status, &ans->res, body.data, body.len, err);
  ev_buf_free(&body);
  return k;
}

emailval_kind emailval_bulk_download(emailval_client *c, const char *job_id, const char *path,
                                     const emailval_download_options *o, const emailval_call_options *opts,
                                     int64_t *size_out, emailval_error **err) {
  if (err != NULL) {
    *err = NULL;
  }
  if (c == NULL || size_out == NULL) {
    return ev_fail_arg(err, NULL, "client and size_out must not be NULL");
  }
  *size_out = 0;
  if (path == NULL) {
    return ev_fail_arg(err, c->a, "path must not be NULL");
  }
  emailval_download_options none = {0};
  if (o == NULL) {
    o = &none;
  }
  ev_call call;
  emailval_kind k =
      results_call(c, job_id, o->filter, o->filters, o->filter_count, o->columns, o->escape_formulas, &call, err);
  if (k != EMAILVAL_OK) {
    return k;
  }
  ev_buf dest;
  ev_buf_init(&dest, c->a);
  k = settle_destination(c, path, &dest, err);
  if (k != EMAILVAL_OK) {
    ev_buf_free(&dest);
    ev_call_free(&call);
    return k;
  }
  const char *dest_path = (const char *)dest.data;
  /* The job id and the options are checked, so the partial file's name stays beside the destination. */
  struct stat st;
  ev_buf part;
  ev_buf_init(&part, c->a);
  ev_buf_puts(&part, dest_path);
  ev_buf_putc(&part, '.');
  ev_buf_puts(&part, job_id);
  ev_buf_putc(&part, '.');
  shape_key(o, &part);
  ev_buf_puts(&part, ".part");
  if (part.failed) {
    ev_buf_free(&part);
    ev_buf_free(&dest);
    ev_call_free(&call);
    return ev_fail_oom(err, c->a);
  }
  const char *part_path = (const char *)part.data;
  bool can_resume = resumable(o);
  bool found;
  k = find_part(c, part_path, &st, &found, err); /* before any request: a link or other non-file there is refused */
  if (k != EMAILVAL_OK) {
    ev_buf_free(&part);
    ev_buf_free(&dest);
    ev_call_free(&call);
    return k;
  }
  part_id id = {0, 0};
  int64_t size = 0;
  if (found && can_resume && o->resume != EMAILVAL_FALSE && st.st_size > 0 &&
      ev_part_continuable(&st, (unsigned long)geteuid())) {
    size = (int64_t)st.st_size;
    id.dev = st.st_dev;
    id.ino = st.st_ino;
  }
  char range[48];
  if (size > 0) {
    ev_snprintf(range, sizeof range, "bytes=%lld-", (long long)size);
    call.range = range;
    call.pass_status = 416;
  }
  ev_answer ans;
  k = ev_send(c, &call, opts, true, &ans, err);
  ev_call_free(&call);
  int64_t n = 0;
  if (k == EMAILVAL_OK) {
    int status = ans.res.status;
    if (size > 0 && status == 206) {
      int64_t total = 0;
      if (!continues_at(ev_response_header(&ans.res, "Content-Range"), size, &total)) {
        k = part_mismatch(c, &ans, err); /* the body is closed unread, the partial file untouched */
      } else {
        k = write_part(c, &ans, open_append(part_path, &id, size), err);
        if (k == EMAILVAL_OK) {
          if (!checked_part(part_path, &id, &st)) {
            k = file_error(c, err);
          } else if ((n = (int64_t)st.st_size) != total) {
            k = part_mismatch(c, &ans, err); /* the partial file keeps what was written */
          }
        }
      }
    } else if (size > 0 && status == 416) {
      char complete[48];
      ev_snprintf(complete, sizeof complete, "bytes */%lld", (long long)size);
      if (ev_streq(ev_response_header(&ans.res, "Content-Range"), complete)) {
        n = size; /* the partial file is already complete */
      } else if (remove(part_path) != 0 && errno != ENOENT) {
        k = file_error(c, err); /* longer than the result file, so not a prefix of it */
      } else {
        k = range_error(c, &ans, err);
      }
    } else {
      /* A fresh download, or the whole file answering a resume: a new partial file from byte 0, nothing appended. */
      k = write_part(c, &ans, open_create(part_path, &id), err);
      if (k == EMAILVAL_OK) {
        if (!checked_part(part_path, &id, &st)) {
          k = file_error(c, err);
        } else {
          n = (int64_t)st.st_size;
        }
      }
    }
    ev_answer_close(&ans);
  }
  if (k == EMAILVAL_OK) {
    k = move_part(c, part_path, &id, dest_path, err); /* on failure the complete partial file stays (resumable
                                                          shapes): the next call moves it after one request */
  }
  if (k != EMAILVAL_OK && !can_resume) {
    remove(part_path); /* best effort: a partial file of this shape can never be continued */
  }
  ev_buf_free(&part);
  ev_buf_free(&dest);
  if (k == EMAILVAL_OK) {
    *size_out = n;
  }
  return k;
}

/* ---- wait ---- */

emailval_kind emailval_bulk_wait(emailval_client *c, const char *job_id, const emailval_wait_options *o,
                                 const emailval_call_options *opts, emailval_bulk_job **out, emailval_error **err) {
  CHECK_OUT(c, out, err);
  if (!valid_job_id(job_id)) {
    return bad_job_id(c, err);
  }
  double interval = (o != NULL && o->interval > 0 && isfinite(o->interval)) ? o->interval : 5.0;
  if (interval < 1) {
    interval = 1;
  }
  double deadline = 0;
  if (o != NULL && o->timeout > 0) {
    deadline = ev_wait_clock(c) + o->timeout;
  }
  for (;;) {
    emailval_bulk_job *job = NULL;
    emailval_kind k = emailval_bulk_get(c, job_id, opts, &job, err);
    if (k != EMAILVAL_OK) {
      return k;
    }
    if (o != NULL && o->on_progress != NULL && o->on_progress(o->ctx, job) != 0) {
      emailval_bulk_job_free(job);
      return ev_fail(err, c->a, EMAILVAL_ERR_CONNECTION, 0, EMAILVAL_CODE_ABORTED, EV_MSG_ABORTED, NULL, false, 0);
    }
    bool stuck = ev_streq(job->status, EMAILVAL_JOB_READY) && job->error_code != NULL && job->error_code[0] != '\0';
    if (emailval_bulk_job_is_terminal(job) || stuck) {
      *out = job;
      return EMAILVAL_OK;
    }
    if (deadline > 0 && ev_wait_clock(c) + interval > deadline) {
      char message[128];
      /* the status only when it is one of ours: the answer could quote the key */
      const char *state = "in an unknown state";
      emailval_string_list known = emailval_bulk_job_statuses();
      for (size_t i = 0; i < known.count; i++) {
        if (ev_streq(job->status, known.items[i])) {
          state = known.items[i];
        }
      }
      ev_snprintf(message, sizeof message, "Bulk job %s is still %s.", job_id, state);
      emailval_bulk_job_free(job);
      return ev_fail(err, c->a, EMAILVAL_ERR_CONNECTION, 0, EMAILVAL_CODE_TIMEOUT, message, NULL, false, 0);
    }
    emailval_bulk_job_free(job);
    k = ev_pause(c, interval, opts != NULL ? opts->cancel : NULL, err);
    if (k != EMAILVAL_OK) {
      return k;
    }
  }
}
