#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include "list.h"

//insert link at the first location
struct node* insertFirstU(struct node *head, int socket, char *username) {
    
   if(findU(head,username) == NULL) {
           
       //create a link
       struct node *link = (struct node*) malloc(sizeof(struct node));

       if (link == NULL) return head;
       link->peers = NULL;
       link->socket = socket;
       snprintf(link->username, sizeof(link->username), "%s", username);
       
       //point it to old first node
       link->next = head;

       //point first to new first node
       head = link;
 
   }
   else
       printf("Duplicate: %s\n", username);
   return head;
}

//find a link with given user
struct node* findU(struct node *head, char* username) {

   //start from the first link
   struct node* current = head;

   //if list is empty
   if(head == NULL) {
      return NULL;
   }

   //navigate through list
    while(strcmp(current->username, username) != 0) {
	
      //if it is last node
      if(current->next == NULL) {
         return NULL;
      } else {
         //go to next link
         current = current->next;
      }
   }      
	
   //if username found, return the current Link
   return current;
}

struct node *findSocket(struct node *head, int socket)
{
    for (; head != NULL; head = head->next)
        if (head->socket == socket) return head;
    return NULL;
}

void removeU(struct node **head, struct node *user)
{
    while (*head != NULL && *head != user) head = &(*head)->next;
    if (*head != NULL) {
        *head = user->next;
        free(user);
    }
}

struct room *findRoom(struct room *rooms, const char *name)
{
    for (; rooms != NULL; rooms = rooms->next)
        if (strcmp(rooms->name, name) == 0) return rooms;
    return NULL;
}

bool addRoom(struct room **rooms, const char *name)
{
    struct room *room = calloc(1, sizeof(*room));
    if (room == NULL) return false;
    snprintf(room->name, sizeof(room->name), "%s", name);
    room->next = *rooms;
    *rooms = room;
    return true;
}

bool hasMember(const struct member *members, const struct node *user)
{
    for (; members != NULL; members = members->next)
        if (members->user == user) return true;
    return false;
}

bool addMember(struct member **members, struct node *user)
{
    if (hasMember(*members, user)) return true;
    struct member *entry = malloc(sizeof(*entry));
    if (entry == NULL) return false;
    entry->user = user;
    entry->next = *members;
    *members = entry;
    return true;
}

void removeMember(struct member **members, const struct node *user)
{
    while (*members != NULL && (*members)->user != user)
        members = &(*members)->next;
    if (*members != NULL) {
        struct member *entry = *members;
        *members = entry->next;
        free(entry);
    }
}

void freeRooms(struct room **rooms)
{
    while (*rooms != NULL) {
        struct room *room = *rooms;
        *rooms = room->next;
        while (room->members != NULL)
            removeMember(&room->members, room->members->user);
        free(room);
    }
}
